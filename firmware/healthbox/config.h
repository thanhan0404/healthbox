// ============================================================================
//  Cấu hình cho Hộp theo dõi sức khỏe (Nhóm 24)
//  Sửa các giá trị dưới đây cho đúng với mạng WiFi và máy tính chạy Mosquitto.
// ============================================================================
#pragma once

// ---- WiFi ----
#define WIFI_SSID       "Nlta"
#define WIFI_PASSWORD   "04042006"

// ---- MQTT broker ----
#define MQTT_HOST       "172.20.10.5"
#define MQTT_PORT       1883
#define MQTT_USER       ""
#define MQTT_PASSWORD   ""
#define MQTT_CLIENT_ID  "healthbox-esp32"

// ---- Tên topic MQTT ----
#define TOPIC_HEARTRATE   "healthbox/heartrate"    // ESP32 -> Node-RED : BPM
#define TOPIC_TEMPERATURE "healthbox/temperature"  // ESP32 -> Node-RED : °C
#define TOPIC_LCD         "healthbox/lcd"          // Node-RED -> ESP32 : "dong 1\ndong 2"
#define TOPIC_LED         "healthbox/led"          // Node-RED -> ESP32 : {"red":true,"yellow":false,"green":true}
#define TOPIC_STATUS      "healthbox/status"       // ESP32 -> Node-RED : online / offline

// ---- Chân kết nối ----
#define PIN_I2C_SDA     8    // GY-MAX30102 + LCD1602 (I2C) dùng chung bus
#define PIN_I2C_SCL     9
#define PIN_ONE_WIRE    4    // DS18B20 (có điện trở kéo lên 4.7kΩ lên 3.3V)
#define PIN_LED_RED     10   // mỗi LED nối tiếp điện trở 220Ω xuống GND
#define PIN_LED_YELLOW  11
#define PIN_LED_GREEN   12

// ---- Ngưỡng phát hiện ngón tay trên MAX30102 ----
// Không đặt tay: IR thường < 10000; đặt tay: thường > 50000. Xem Serial để chỉnh.
#define FINGER_IR_THRESHOLD  50000

// ---- Chu kỳ gửi dữ liệu (ms) ----
#define HEARTRATE_PUBLISH_MS    2000
#define TEMPERATURE_PUBLISH_MS  2000
