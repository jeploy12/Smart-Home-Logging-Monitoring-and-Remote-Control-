Smart Home Logging, Monitoring and Remote Control

Project Overview
An IoT-based Smart Home Monitoring System using ESP32 to collect and monitor temperature, humidity, light, and motion data from four different rooms. Sensor readings are transmitted through MQTT, stored in InfluxDB, and visualized using Grafana.

Technologies Used
- ESP32
- ESP-IDF / PlatformIO
- DHT11 Temperature and Humidity Sensor
- PIR Motion Sensor
- LDR Light Sensor
- SG90 Servo Motor
- Mosquitto MQTT Broker
- Telegraf
- InfluxDB 3
- Grafana

Monitored Rooms
1. Bedroom
2. Living Room
3. Kitchen
4. Bathroom

#Hardware Pin Configuration

Component                ESP32 GPIO 

| DHT11                 | GPIO 4  |
| PIR Sensor            | GPIO 27 |
| LDR                   | GPIO 34 |
| SG90 Servo Signal     | GPIO 18 |

System Architecture


ESP32 Sensors
     |
     v
Wi-Fi / MQTT
     |
     v
Mosquitto MQTT Broker
     |
     v
Telegraf
     |
     v
InfluxDB 3
     |
     v
Grafana Dashboard


Grafana Dashboard

Grafana is used to visualize and monitor sensor readings from the four rooms.

The dashboard contains four monitoring panels:

- Bedroom Monitoring
- Living Room Monitoring
- Kitchen Monitoring
- Bathroom Monitoring

Each panel displays:
- Temperature
- Humidity
- Light Status
- Motion Status

Value Mapping

| Sensor Value         Display 

| Light: 0            Dark 
| Light: 1            Bright 
| Motion: 0            No Motion 
| Motion: 1            Motion Detected 

MQTT Configuration

Each ESP32 publishes sensor readings using a dedicated MQTT topic.

| Room                 MQTT Topic 

| Bedroom         `smarthome/bedroom`
| Living Room     `smarthome/livingroom`
| Kitchen         `smarthome/kitchen` 
| Bathroom        `smarthome/bathroom`

InfluxDB Configuration

- Database: `smarthome`
- Table: `esp32_test`

InfluxDB 3 stores the sensor readings as time-series data for monitoring and visualization.

Servo Motor Integration

The SG90 servo motor is connected to ESP32 GPIO 18 and controlled using PWM.

The servo test includes the following positions:
- 0°
- 90°
- 180°
- Return to 0°

An external regulated 5V supply is used to power the servo, with a common ground connected to the ESP32.

Testing Results

  Component                         Result 
 

| ESP32 Firmware Upload            Successful 
| Wi-Fi Connection                 Successful 
| MQTT Communication               Successful 
| DHT11 Sensor                     Successful 
| PIR Motion Sensor                Successful
| LDR Sensor                       Successful 
| InfluxDB Data Storage            Successful 
| Grafana Dashboard                Successful 
| SG90 Servo Motor                 Successful 

Project Status

Successfully implemented and tested.

The project demonstrates multi-room IoT monitoring, wireless communication, time-series data storage, dashboard visualization, and basic servo motor control.

Author

Jeploy12

GitHub Repository

[Smart Home Logging, Monitoring and Remote Control](https://github.com/jeploy12/Smart-Home-Logging-Monitoring-and-Remote-Control-)