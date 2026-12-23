
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "nvs_flash.h"
#include "mqtt_client.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"

// =================================================
// WIFI CONFIGURATION
// =================================================

#define WIFI_SSID       "SmartHome_IoT"
#define WIFI_PASSWORD   "SmartHome2026!"

// =================================================
// MQTT CONFIGURATION
// =================================================

#define MQTT_BROKER_URI "mqtt://192.168.137.1:1883"

// =================================================
// ROOM CONFIGURATION
// =================================================

// 0 = Bedroom
// 1 = Living Room
// 2 = Kitchen
// 3 = Bathroom

#define ROOM_ID 3

#if ROOM_ID == 0
#define ROOM_NAME "bedroom"
#elif ROOM_ID == 1
#define ROOM_NAME "livingroom"
#elif ROOM_ID == 2
#define ROOM_NAME "kitchen"
#elif ROOM_ID == 3
#define ROOM_NAME "bathroom"
#else
#error "Invalid ROOM_ID"
#endif

// =================================================
// SENSOR AND SERVO PINS
// =================================================

#define DHT11_PIN GPIO_NUM_4
#define PIR_PIN   GPIO_NUM_27
#define SERVO_PIN GPIO_NUM_18

#define LDR_CHANNEL ADC_CHANNEL_6

#define SENSOR_INTERVAL_MS 5000

// Servo configuration
#define SERVO_MIN_US       500
#define SERVO_MAX_US       2500
#define SERVO_PERIOD_US    20000

static const char *TAG = "SMART_HOME";

static esp_mqtt_client_handle_t mqtt_client;
static adc_oneshot_unit_handle_t adc_handle;

static bool mqtt_connected = false;
static bool mqtt_started = false;

static char mqtt_topic[64];

// =================================================
// SG90 SERVO FUNCTIONS
// =================================================

static void servo_init(void)
{
    ledc_timer_config_t timer_config = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 50,
        .clk_cfg = LEDC_AUTO_CLK
    };

    ESP_ERROR_CHECK(ledc_timer_config(&timer_config));

    ledc_channel_config_t channel_config = {
        .gpio_num = SERVO_PIN,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0
    };

    ESP_ERROR_CHECK(ledc_channel_config(&channel_config));

    ESP_LOGI(TAG, "SG90 Servo initialized on GPIO 18");
}

static void servo_set_angle(int angle)
{
    if (angle < 0) angle = 0;
    if (angle > 180) angle = 180;

    int pulse_us = SERVO_MIN_US +
        ((SERVO_MAX_US - SERVO_MIN_US) * angle / 180);

    uint32_t duty =
        (pulse_us * 8191) / SERVO_PERIOD_US;

    ESP_ERROR_CHECK(
        ledc_set_duty(
            LEDC_LOW_SPEED_MODE,
            LEDC_CHANNEL_0,
            duty
        )
    );

    ESP_ERROR_CHECK(
        ledc_update_duty(
            LEDC_LOW_SPEED_MODE,
            LEDC_CHANNEL_0
        )
    );

    ESP_LOGI(TAG, "Servo angle: %d degrees", angle);
}

static void servo_test(void)
{
    ESP_LOGI(TAG, "Starting SG90 servo test");

    servo_set_angle(0);
    vTaskDelay(pdMS_TO_TICKS(1000));

    servo_set_angle(90);
    vTaskDelay(pdMS_TO_TICKS(1000));

    servo_set_angle(180);
    vTaskDelay(pdMS_TO_TICKS(1000));

    servo_set_angle(0);
    vTaskDelay(pdMS_TO_TICKS(1000));

    ESP_LOGI(TAG, "Servo test completed");
}

// =================================================
// DHT11 FUNCTIONS
// =================================================

static bool wait_dht_level(int level, int timeout_us)
{
    int64_t start = esp_timer_get_time();

    while (gpio_get_level(DHT11_PIN) != level) {
        if (esp_timer_get_time() - start > timeout_us) {
            return false;
        }
    }

    return true;
}

static bool read_dht11(float *temperature, float *humidity)
{
    uint8_t data[5] = {0};

    gpio_set_direction(DHT11_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level(DHT11_PIN, 0);

    vTaskDelay(pdMS_TO_TICKS(20));

    gpio_set_level(DHT11_PIN, 1);
    esp_rom_delay_us(30);

    gpio_set_direction(DHT11_PIN, GPIO_MODE_INPUT);

    if (!wait_dht_level(0, 100)) return false;
    if (!wait_dht_level(1, 100)) return false;
    if (!wait_dht_level(0, 100)) return false;

    for (int i = 0; i < 40; i++) {

        if (!wait_dht_level(1, 100)) return false;

        int64_t pulse_start = esp_timer_get_time();

        if (!wait_dht_level(0, 100)) return false;

        int pulse_length = esp_timer_get_time() - pulse_start;

        data[i / 8] <<= 1;

        if (pulse_length > 40) {
            data[i / 8] |= 1;
        }
    }

    uint8_t checksum =
        data[0] + data[1] + data[2] + data[3];

    if (checksum != data[4]) {
        ESP_LOGW(TAG, "DHT11 checksum error");
        return false;
    }

    *humidity = data[0] + data[1] / 10.0f;
    *temperature = data[2] + data[3] / 10.0f;

    return true;
}

// =================================================
// ADC / LDR INITIALIZATION
// =================================================

static void ldr_init(void)
{
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = ADC_UNIT_1
    };

    ESP_ERROR_CHECK(
        adc_oneshot_new_unit(&init_config, &adc_handle)
    );

    adc_oneshot_chan_cfg_t channel_config = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT
    };

    ESP_ERROR_CHECK(
        adc_oneshot_config_channel(
            adc_handle,
            LDR_CHANNEL,
            &channel_config
        )
    );
}

// =================================================
// MQTT EVENT HANDLER
// =================================================

static void mqtt_event_handler(
    void *args,
    esp_event_base_t base,
    int32_t event_id,
    void *event_data)
{
    switch (event_id) {

        case MQTT_EVENT_CONNECTED:
            mqtt_connected = true;
            ESP_LOGI(TAG, "MQTT CONNECTED");
            ESP_LOGI(TAG, "Room: %s", ROOM_NAME);
            ESP_LOGI(TAG, "Topic: %s", mqtt_topic);
            break;

        case MQTT_EVENT_DISCONNECTED:
            mqtt_connected = false;
            ESP_LOGW(TAG, "MQTT DISCONNECTED");
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT ERROR");
            break;

        default:
            break;
    }
}

// =================================================
// WIFI EVENT HANDLER
// =================================================

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data)
{
    if (event_base == WIFI_EVENT &&
        event_id == WIFI_EVENT_STA_START) {

        esp_wifi_connect();
    }

    else if (event_base == WIFI_EVENT &&
             event_id == WIFI_EVENT_STA_DISCONNECTED) {

        mqtt_connected = false;

        ESP_LOGW(TAG, "WiFi disconnected. Reconnecting...");
        esp_wifi_connect();
    }

    else if (event_base == IP_EVENT &&
             event_id == IP_EVENT_STA_GOT_IP) {

        ip_event_got_ip_t *event =
            (ip_event_got_ip_t *)event_data;

        ESP_LOGI(TAG, "WiFi connected!");

        ESP_LOGI(
            TAG,
            "ESP32 IP: " IPSTR,
            IP2STR(&event->ip_info.ip)
        );

        if (!mqtt_started) {
            mqtt_started = true;

            ESP_ERROR_CHECK(
                esp_mqtt_client_start(mqtt_client)
            );
        }
    }
}

// =================================================
// WIFI INITIALIZATION
// =================================================

static void wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());

    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();

    ESP_ERROR_CHECK(esp_wifi_init(&config));

    ESP_ERROR_CHECK(
        esp_event_handler_register(
            WIFI_EVENT,
            ESP_EVENT_ANY_ID,
            wifi_event_handler,
            NULL
        )
    );

    ESP_ERROR_CHECK(
        esp_event_handler_register(
            IP_EVENT,
            IP_EVENT_STA_GOT_IP,
            wifi_event_handler,
            NULL
        )
    );

    wifi_config_t wifi_config = {0};

    strncpy(
        (char *)wifi_config.sta.ssid,
        WIFI_SSID,
        sizeof(wifi_config.sta.ssid) - 1
    );

    strncpy(
        (char *)wifi_config.sta.password,
        WIFI_PASSWORD,
        sizeof(wifi_config.sta.password) - 1
    );

    wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    ESP_ERROR_CHECK(
        esp_wifi_set_config(WIFI_IF_STA, &wifi_config)
    );

    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Connecting to WiFi...");
}

// =================================================
// MQTT INITIALIZATION
// =================================================

static void mqtt_init(void)
{
    snprintf(
        mqtt_topic,
        sizeof(mqtt_topic),
        "smarthome/%s",
        ROOM_NAME
    );

    esp_mqtt_client_config_t mqtt_config = {
        .broker.address.uri = MQTT_BROKER_URI
    };

    mqtt_client = esp_mqtt_client_init(&mqtt_config);

    ESP_ERROR_CHECK(
        esp_mqtt_client_register_event(
            mqtt_client,
            ESP_EVENT_ANY_ID,
            mqtt_event_handler,
            NULL
        )
    );
}

// =================================================
// MAIN APPLICATION
// =================================================

void app_main(void)
{
    // Initialize NVS
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {

        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);

    // Configure PIR
    gpio_config_t pir_config = {
        .pin_bit_mask = (1ULL << PIR_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    ESP_ERROR_CHECK(gpio_config(&pir_config));

    // Configure DHT11
    gpio_set_direction(DHT11_PIN, GPIO_MODE_INPUT);
    gpio_set_pull_mode(DHT11_PIN, GPIO_PULLUP_ONLY);

    // Initialize sensors
    ldr_init();

    // Initialize servo and test movement
    servo_init();
    servo_test();

    // Initialize MQTT and WiFi
    mqtt_init();
    wifi_init();

    ESP_LOGI(TAG, "================================");
    ESP_LOGI(TAG, "SMART HOME MONITORING");
    ESP_LOGI(TAG, "ROOM: %s", ROOM_NAME);
    ESP_LOGI(TAG, "TOPIC: %s", mqtt_topic);
    ESP_LOGI(TAG, "SERVO: GPIO 18");
    ESP_LOGI(TAG, "================================");

    while (1) {

        if (mqtt_connected) {

            float temperature = 0;
            float humidity = 0;

            int motion = gpio_get_level(PIR_PIN);
            int light_raw = 0;

            ESP_ERROR_CHECK(
                adc_oneshot_read(
                    adc_handle,
                    LDR_CHANNEL,
                    &light_raw
                )
            );

            // 1 = bright, 0 = dark
            int light = (light_raw > 2000) ? 1 : 0;

            if (read_dht11(&temperature, &humidity)) {

                char payload[256];

                snprintf(
                    payload,
                    sizeof(payload),
                    "{"
                    "\"device\":\"ESP32\","
                    "\"room\":\"%s\","
                    "\"status\":\"online\","
                    "\"temperature\":%.1f,"
                    "\"humidity\":%.1f,"
                    "\"motion\":%d,"
                    "\"light\":%d"
                    "}",
                    ROOM_NAME,
                    temperature,
                    humidity,
                    motion,
                    light
                );

                int msg_id = esp_mqtt_client_publish(
                    mqtt_client,
                    mqtt_topic,
                    payload,
                    0,
                    1,
                    0
                );

                ESP_LOGI(TAG, "Published: %s", payload);
                ESP_LOGI(TAG, "Message ID: %d", msg_id);

            } else {

                ESP_LOGW(TAG, "DHT11 read failed");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(SENSOR_INTERVAL_MS));
    }
}
