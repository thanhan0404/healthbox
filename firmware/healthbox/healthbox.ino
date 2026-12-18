#include <WiFi.h>
#include <Wire.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <LiquidCrystal_I2C.h>
#include "MAX30105.h"     // thư viện SparkFun dùng chung cho MAX30102 / MAX30105
#include "heartRate.h"    // thuật toán phát hiện nhịp đập của SparkFun

#include "config.h"

// ----------------------------------------------------------------------------
//  Đối tượng toàn cục
// ----------------------------------------------------------------------------
WiFiClient        wifiClient;
PubSubClient      mqtt(wifiClient);

OneWire           oneWire(PIN_ONE_WIRE);
DallasTemperature tempSensor(&oneWire);

MAX30105          hrSensor;            // dùng được cho GY-MAX30102
bool              hrReady = false;

LiquidCrystal_I2C *lcd = nullptr;   // tạo sau khi dò được địa chỉ I2C (0x27 hoặc 0x3F)

// Nhịp tim: trung bình 4 nhịp gần nhất
const uint8_t RATE_SIZE = 4;
uint8_t  rates[RATE_SIZE];
uint8_t  rateSpot = 0, rateCount = 0;
float    beatAvg = 0;
uint32_t lastBeatMs = 0;
bool     fingerOn = false;

uint32_t lastHeartPublishMs = 0;
uint32_t lastTempRequestMs  = 0;
bool     tempConversionPending = false;
uint32_t lastWifiAttemptMs  = 0;
uint32_t lastMqttAttemptMs  = 0;
bool     wifiWasConnected   = false;

// Trạng thái hiện tại của LED (để giữ nguyên LED không được nhắc tới trong lệnh)
bool ledRed = false, ledYellow = false, ledGreen = false;

// ----------------------------------------------------------------------------
//  LCD1602
// ----------------------------------------------------------------------------

// Dò địa chỉ LCD trên bus I2C. Module PCF8574 thường là 0x27, PCF8574A là 0x3F.
uint8_t findLcdAddress() {
  const uint8_t candidates[] = {0x27, 0x3F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26,
                                0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E};
  for (uint8_t addr : candidates) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) return addr;
  }
  return 0;
}

// Chuyển chuỗi UTF-8 sang ký tự LCD hiển thị được (LCD1602 không có tiếng Việt).
// "°" (UTF-8 C2 B0) -> ký tự độ 0xDF trong ROM HD44780; ký tự lạ khác -> bỏ qua.
String toLcdText(const String &in) {
  String out;
  for (size_t i = 0; i < in.length(); i++) {
    uint8_t c = (uint8_t)in[i];
    if (c == 0xC2 && i + 1 < in.length() && (uint8_t)in[i + 1] == 0xB0) {
      out += (char)0xDF;
      i++;
    } else if (c >= 0x20 && c < 0x7F) {
      out += (char)c;
    } else if (c >= 0xC0) {
      // bỏ qua các byte tiếp theo của ký tự UTF-8 nhiều byte
      while (i + 1 < in.length() && ((uint8_t)in[i + 1] & 0xC0) == 0x80) i++;
    }
  }
  return out;
}

void lcdShow(const String &line1, const String &line2) {
  if (!lcd) return;
  String l1 = toLcdText(line1), l2 = toLcdText(line2);
  // Ghi đè đủ 16 ký tự thay vì lcd.clear() để màn hình không bị nháy
  char buf[17];
  snprintf(buf, sizeof(buf), "%-16.16s", l1.c_str());
  lcd->setCursor(0, 0);
  lcd->print(buf);
  snprintf(buf, sizeof(buf), "%-16.16s", l2.c_str());
  lcd->setCursor(0, 1);
  lcd->print(buf);
}

// In ra Serial các thiết bị trên bus I2C (MAX30102 = 0x57, LCD = 0x27 hoặc 0x3F)
void scanI2C() {
  Serial.print("[I2C] Thiet bi tim thay:");
  uint8_t n = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf(" 0x%02X", addr);
      n++;
    }
  }
  Serial.println(n ? "" : " (khong co - kiem tra day SDA/SCL)");
}

// ----------------------------------------------------------------------------
//  LED
// ----------------------------------------------------------------------------
void applyLeds() {
  digitalWrite(PIN_LED_RED,    ledRed    ? HIGH : LOW);
  digitalWrite(PIN_LED_YELLOW, ledYellow ? HIGH : LOW);
  digitalWrite(PIN_LED_GREEN,  ledGreen  ? HIGH : LOW);
}

// Đọc giá trị bật/tắt dạng true/false, 1/0 hoặc "on"/"off"
bool readSwitch(JsonVariantConst v, bool current) {
  if (v.isNull()) return current;
  if (v.is<bool>()) return v.as<bool>();
  if (v.is<int>()) return v.as<int>() != 0;
  if (v.is<const char *>()) {
    String s = v.as<const char *>();
    s.toLowerCase();
    return s == "on" || s == "true" || s == "1";
  }
  return current;
}

// ----------------------------------------------------------------------------
//  MQTT
// ----------------------------------------------------------------------------
void onMqttMessage(char *topic, byte *payload, unsigned int length) {
  String msg;
  msg.reserve(length);
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];

  Serial.printf("[MQTT] <- %s : %s\n", topic, msg.c_str());

  if (strcmp(topic, TOPIC_LCD) == 0) {
    // ID 2: hai dòng chữ, phân tách bằng ký tự xuống dòng
    int nl = msg.indexOf('\n');
    if (nl >= 0) lcdShow(msg.substring(0, nl), msg.substring(nl + 1));
    else         lcdShow(msg, "");
  } else if (strcmp(topic, TOPIC_LED) == 0) {
    // ID 4: {"red":true,"yellow":false,"green":true}
    JsonDocument doc;
    if (deserializeJson(doc, msg) != DeserializationError::Ok) {
      Serial.println("[LED] JSON khong hop le");
      return;
    }
    const JsonDocument &cdoc = doc;   // truy cập chỉ đọc -> JsonVariantConst
    ledRed    = readSwitch(cdoc["red"],    ledRed);
    ledYellow = readSwitch(cdoc["yellow"], ledYellow);
    ledGreen  = readSwitch(cdoc["green"],  ledGreen);
    applyLeds();
  }
}

void connectMqtt() {
  Serial.printf("[MQTT] Ket noi toi %s:%d ...\n", MQTT_HOST, MQTT_PORT);
  bool ok;
  const char *user = strlen(MQTT_USER) ? MQTT_USER : nullptr;
  const char *pass = strlen(MQTT_PASSWORD) ? MQTT_PASSWORD : nullptr;
  // Last Will: broker tự gửi "offline" nếu ESP32 mất kết nối đột ngột
  ok = mqtt.connect(MQTT_CLIENT_ID, user, pass, TOPIC_STATUS, 1, true, "offline");
  if (!ok) {
    Serial.printf("[MQTT] That bai, ma loi = %d\n", mqtt.state());
    lcdShow("LOI KET NOI MQTT", MQTT_HOST);
    return;
  }
  Serial.println("[MQTT] Da ket noi");
  mqtt.publish(TOPIC_STATUS, "online", true);
  mqtt.subscribe(TOPIC_LCD, 1);
  mqtt.subscribe(TOPIC_LED, 1);
  // Nếu có tin nhắn LCD được giữ lại (retained) trên broker, nó sẽ ghi đè dòng này
  lcdShow("DA KET NOI", "CHO LENH TU WEB");
}

// Giữ kết nối WiFi + MQTT mà không chặn vòng lặp quá lâu
// (MAX30102 cần được đọc FIFO thường xuyên).
void maintainConnections() {
  uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    if (wifiWasConnected) {
      wifiWasConnected = false;
      Serial.println("[WiFi] Mat ket noi");
      lcdShow("MAT KET NOI WIFI", "DANG THU LAI...");
    }
    if (now - lastWifiAttemptMs > 10000) {
      lastWifiAttemptMs = now;
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    }
    return;
  }

  if (!wifiWasConnected) {
    wifiWasConnected = true;
    Serial.printf("[WiFi] Da ket noi, IP = %s\n", WiFi.localIP().toString().c_str());
    lcdShow("WIFI OK", WiFi.localIP().toString());
    lastMqttAttemptMs = 0;
  }

  if (!mqtt.connected() && (lastMqttAttemptMs == 0 || now - lastMqttAttemptMs > 5000)) {
    lastMqttAttemptMs = now;
    connectMqtt();
  }
}

// ----------------------------------------------------------------------------
//  ID 1 — Nhịp tim (GY-MAX30102)
// ----------------------------------------------------------------------------
void resetHeartRate() {
  rateSpot = 0;
  rateCount = 0;
  beatAvg = 0;
}

void handleHeartRate() {
  if (!hrReady) return;

  // Đọc tất cả mẫu mới trong FIFO của cảm biến (100 mẫu/giây), không chờ
  hrSensor.check();
  while (hrSensor.available()) {
    uint32_t ir = hrSensor.getFIFOIR();
    hrSensor.nextSample();

    if (ir < FINGER_IR_THRESHOLD) {        // không có ngón tay trên cảm biến
      if (fingerOn) Serial.println("[MAX30102] Da bo ngon tay ra");
      fingerOn = false;
      resetHeartRate();
      continue;
    }
    fingerOn = true;

    if (checkForBeat((int32_t)ir)) {       // phát hiện một nhịp đập
      uint32_t now = millis();
      uint32_t delta = now - lastBeatMs;
      lastBeatMs = now;
      float bpm = 60000.0f / delta;
      if (bpm > 30 && bpm < 220) {
        rates[rateSpot] = (uint8_t)bpm;
        rateSpot = (rateSpot + 1) % RATE_SIZE;
        if (rateCount < RATE_SIZE) rateCount++;
        uint16_t sum = 0;
        for (uint8_t i = 0; i < rateCount; i++) sum += rates[i];
        beatAvg = (float)sum / rateCount;
      }
    }
  }

  uint32_t now = millis();
  if (now - lastHeartPublishMs < HEARTRATE_PUBLISH_MS) return;
  lastHeartPublishMs = now;

  // Chỉ gửi khi đang đặt tay, đã đủ 4 nhịp để lấy trung bình và vừa có nhịp trong 3 giây
  if (!fingerOn || rateCount < RATE_SIZE || now - lastBeatMs > 3000) {
    Serial.println(fingerOn ? "[MAX30102] Dang do, giu yen ngon tay..."
                            : "[MAX30102] Chua dat ngon tay len cam bien");
    return;
  }

  char buf[8];
  snprintf(buf, sizeof(buf), "%d", (int)roundf(beatAvg));
  Serial.printf("[MAX30102] BPM = %s\n", buf);
  if (mqtt.connected()) mqtt.publish(TOPIC_HEARTRATE, buf);
}

// ----------------------------------------------------------------------------
//  ID 3 — Nhiệt độ (DS18B20)
// ----------------------------------------------------------------------------
void handleTemperature() {
  uint32_t now = millis();

  // Bước 1: yêu cầu cảm biến chuyển đổi (không chờ, để không chặn MAX30102)
  if (!tempConversionPending && now - lastTempRequestMs >= TEMPERATURE_PUBLISH_MS) {
    tempSensor.requestTemperatures();
    lastTempRequestMs = now;
    tempConversionPending = true;
    return;
  }

  // Bước 2: độ phân giải 12 bit cần tối đa 750 ms để chuyển đổi
  if (tempConversionPending && now - lastTempRequestMs >= 800) {
    tempConversionPending = false;
    float c = tempSensor.getTempCByIndex(0);

    // -127 = mất kết nối; 85 = giá trị mặc định khi vừa cấp nguồn
    if (c == DEVICE_DISCONNECTED_C || c == 85.0f || c < -10 || c > 60) {
      Serial.printf("[DS18B20] Gia tri khong hop le: %.2f\n", c);
      return;
    }

    char buf[10];
    snprintf(buf, sizeof(buf), "%.1f", c);
    Serial.printf("[DS18B20] Nhiet do = %s C\n", buf);
    if (mqtt.connected()) mqtt.publish(TOPIC_TEMPERATURE, buf);
  }
}

// ----------------------------------------------------------------------------
//  setup / loop
// ----------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== HOP THEO DOI SUC KHOE - NHOM 24 ===");

  // LED
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_GREEN, OUTPUT);
  applyLeds();

  // I2C + LCD
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(100000);   // 100 kHz: phù hợp cả MAX30102 và mạch PCF8574 của LCD
  scanI2C();
  uint8_t lcdAddr = findLcdAddress();
  if (lcdAddr) {
    Serial.printf("[LCD] Tim thay LCD tai dia chi 0x%02X\n", lcdAddr);
    lcd = new LiquidCrystal_I2C(lcdAddr, 16, 2);
    lcd->init();
    lcd->backlight();
    lcdShow("HOP SUC KHOE", "DANG KHOI DONG..");
  } else {
    Serial.println("[LCD] Khong tim thay LCD tren bus I2C!");
  }

  // DS18B20
  tempSensor.begin();
  tempSensor.setResolution(12);
  tempSensor.setWaitForConversion(false);
  Serial.printf("[DS18B20] So cam bien tim thay: %d\n", tempSensor.getDeviceCount());

  // GY-MAX30102 (địa chỉ I2C 0x57)
  if (hrSensor.begin(Wire, I2C_SPEED_STANDARD)) {
    hrReady = true;
    // độ sáng LED 0x1F, trung bình 4 mẫu, chế độ Red+IR, 400 mẫu/s, độ rộng xung 411 µs, ADC 4096
    hrSensor.setup(0x1F, 4, 2, 400, 411, 4096);
    hrSensor.setPulseAmplitudeRed(0x0A);   // LED đỏ chỉ để báo đang hoạt động
    hrSensor.setPulseAmplitudeGreen(0);
    Serial.println("[MAX30102] Khoi tao thanh cong");
  } else {
    Serial.println("[MAX30102] Khoi tao THAT BAI - kiem tra day noi!");
    lcdShow("LOI MAX30102", "KIEM TRA DAY NOI");
    delay(2000);
  }

  // WiFi + MQTT
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiAttemptMs = millis();
  lcdShow("DANG KET NOI", "WIFI...");

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  mqtt.setBufferSize(512);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(3);
}

void loop() {
  handleHeartRate();
  maintainConnections();
  if (mqtt.connected()) mqtt.loop();
  handleHeartRate();
  handleTemperature();
}
