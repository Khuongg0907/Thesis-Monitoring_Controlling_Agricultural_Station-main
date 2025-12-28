/*------------------------------------------------COREIOT------------------------------------------------*/
// library
#include <Arduino.h>
#include <Arduino_MQTT_Client.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "DHT.h"
#include "DHT20.h"
#include <ThingsBoard.h>
#include <array>
#include <getSensorData.h>
#include <ota.h>

// ==== CẤU HÌNH CHÂN (PINOUT) ====
// I2C
#define SDA_PIN 11
#define SCL_PIN 12

// RELAY
#define RELAY_1 1
#define RELAY_2 2
#define RELAY_3 3
#define RELAY_4 4

// ==== WIFI & SERVER ====
const char WIFI_SSID[] = "ACLAB";
const char WIFI_PASSWORD[] = "ACLAB2023";

const char THINGSBOARD_SERVER[] = "app.coreiot.io";
const uint16_t THINGSBOARD_PORT = 1883;

// ==== ACCESS TOKENS ====
const char ACCESS_TOKEN_SWITCH[] = "3X3T0yYsBi3rbGgOjb7J";      // Điều khiển Relay + Lắng nghe Attributes
const char ACCESS_TOKEN_DHT20[] = "lXAtMpOYvU8UGMejJVq4";       // Telemetry: Temp/Humid
const char ACCESS_TOKEN_WATER_METER[] = "1D6PTFs3tWOWwhAQkHme"; // Telemetry: Pulse Counter

// ==== GLOBAL OBJECTS ====
const uint16_t MAX_MESSAGE_SIZE = 2048;

WiFiClient espClient1; // SWITCH + RPC + ATTRIBUTES
WiFiClient espClient2; // DHT20
WiFiClient espClient3; // WATER METER

Arduino_MQTT_Client mqttClient1(espClient1);
Arduino_MQTT_Client mqttClient2(espClient2);
Arduino_MQTT_Client mqttClient3(espClient3);

ThingsBoard tbSwitch(mqttClient1, MAX_MESSAGE_SIZE, 16);
ThingsBoard tbDHT20(mqttClient2, MAX_MESSAGE_SIZE, 16);
ThingsBoard tbWaterMeter(mqttClient3, MAX_MESSAGE_SIZE, 16);

DHT20 dht20;

// ==== TRẠNG THÁI HỆ THỐNG ====
volatile bool switch1 = false; // Trạng thái Relay 1
volatile bool switch2 = false; // Trạng thái Relay 2
bool RPCSubscribed = false;
bool SharedAttrSubscribed = false;

// ==== TƯỚI TIÊU & ĐỒNG HỒ NƯỚC ====
bool irrigationState = false; // Biến này sẽ được đồng bộ từ Server qua Shared Attribute
unsigned long lastPulseCounterSent = 0;
unsigned long pulseCounter = 0;
const unsigned long PULSE_COUNTER_INTERVAL = 5000; // 5s gửi 1 lần
const unsigned long PULSE_INCREMENT = 70;          // Tăng 70 xung mỗi lần giả lập

// Cấu hình Relay (Active Low/High)
const bool RELAY_ACTIVE_LOW = false;

// ==== KHAI BÁO HÀM (Forward Declarations) ====
void processSharedAttributeUpdate(const JsonObjectConst &data);
RPC_Response RPC_SmartSwitch(const RPC_Data &data);
void connectToCoreIoT(void *pvParameters);
void reconnectWiFi(void *pvParameters);
void readDHT20(void *pvParameters);
void irrigationMonitorTask(void *pvParameters);

// ================================================================
//                      PHẦN CỨNG & TIỆN ÍCH
// ================================================================

void setupRelays()
{
  pinMode(RELAY_1, OUTPUT);
  pinMode(RELAY_2, OUTPUT);
  pinMode(RELAY_3, OUTPUT);
  pinMode(RELAY_4, OUTPUT);
  // Khởi tạo trạng thái tắt
  digitalWrite(RELAY_1, RELAY_ACTIVE_LOW ? HIGH : LOW);
  digitalWrite(RELAY_2, RELAY_ACTIVE_LOW ? HIGH : LOW);
  digitalWrite(RELAY_3, RELAY_ACTIVE_LOW ? HIGH : LOW);
  digitalWrite(RELAY_4, RELAY_ACTIVE_LOW ? HIGH : LOW);
}

void setRelayState(int relayNumber, bool on)
{
  digitalWrite(relayNumber, RELAY_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
}

void initWiFi()
{
  Serial.println("Connecting to WiFi ...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");
  }
  Serial.println(" WiFi connected!");
}

void reconnectWiFi(void *pvParameters)
{
  (void)pvParameters;
  while (true)
  {
    if (WiFi.status() != WL_CONNECTED)
    {
      initWiFi();
    }
    vTaskDelay(60000 / portTICK_PERIOD_MS);
  }
}

// ================================================================
//               XỬ LÝ SHARED ATTRIBUTES (MỚI)
// ================================================================

// Hàm callback xử lý khi nhận được thuộc tính "irrigationState"
void processSharedAttributeUpdate(const JsonObjectConst &data)
{
  // IN RA TẤT CẢ DỮ LIỆU NHẬN ĐƯỢC
  Serial.println("\n========== SHARED ATTRIBUTES RECEIVED ==========");
  Serial.print("Raw JSON: ");
  serializeJson(data, Serial);
  Serial.println();

  // Duyệt qua tất cả key-value
  for (JsonPairConst kv : data)
  {
    Serial.print("  Key: ");
    Serial.print(kv.key().c_str());
    Serial.print(" = ");

    if (kv.value().is<bool>())
    {
      Serial.print("(bool) ");
      Serial.println(kv.value().as<bool>() ? "true" : "false");
    }
    else if (kv.value().is<int>())
    {
      Serial.print("(int) ");
      Serial.println(kv.value().as<int>());
    }
    else if (kv.value().is<float>())
    {
      Serial.print("(float) ");
      Serial.println(kv.value().as<float>());
    }
    else if (kv.value().is<const char *>())
    {
      Serial.print("(string) ");
      Serial.println(kv.value().as<const char *>());
    }
    else if (kv.value().is<JsonObjectConst>())
    {
      Serial.print("(object) ");
      serializeJson(kv.value(), Serial);
      Serial.println();
    }
    else
    {
      Serial.println("(unknown type)");
    }
  }
  Serial.println("================================================\n");

  // Xử lý irrigationState nếu có
  if (data.containsKey("irrigationState"))
  {
    Serial.println("[ATTR] Đã nhận irrigationState");

    // Xử lý cả String ("ON"/"OFF"/"DONE") và Boolean (true/false)
    bool newState = false;
    if (data["irrigationState"].is<bool>())
    {
      newState = data["irrigationState"].as<bool>();
      Serial.println("[ATTR] Type: Boolean, Value: " + String(newState));
    }
    else if (data["irrigationState"].is<const char *>())
    {
      String stateStr = data["irrigationState"].as<String>();
      newState = (stateStr == "ON");
      Serial.println("[ATTR] Type: String, Value: " + stateStr);
    }

    if (newState != irrigationState)
    {
      irrigationState = newState;
      Serial.println("[ATTR] Trạng thái tưới mới: " + String(irrigationState ? "ON" : "OFF"));

      // Đồng bộ Relay
      switch1 = irrigationState;
      setRelayState(RELAY_1, switch1);

      // Gửi xác nhận lại Telemetry
      if (tbSwitch.connected())
      {
        tbSwitch.sendTelemetryData("switch1", switch1);
        tbSwitch.sendTelemetryData("irrigationState", switch1);
      }

      // Xử lý bộ đếm nước
      if (irrigationState)
      {
        Serial.println("[IRRIGATION] Bắt đầu đếm nước...");
        lastPulseCounterSent = millis();
        pulseCounter = 0;
      }
      else
      {
        Serial.println("[IRRIGATION] Dừng đếm nước.");
      }
    }
  }

  // Xử lý irrigationTask nếu có
  if (data.containsKey("irrigationTask"))
  {
    JsonObjectConst task = data["irrigationTask"].as<JsonObjectConst>();
    Serial.println("\n[TASK] Nhận Irrigation Task:");
    if (task.containsKey("startTs"))
    {
      Serial.println("  Start Time: " + String(task["startTs"].as<long long>()));
    }
    if (task.containsKey("durationThreshold"))
    {
      Serial.println("  Duration: " + String(task["durationThreshold"].as<int>()) + " ms");
    }
    if (task.containsKey("consumptionThreshold"))
    {
      Serial.println("  Target Volume: " + String(task["consumptionThreshold"].as<int>()) + " L");
    }
  }

  // Xử lý currentIrrigationWaterConsumption nếu có
  if (data.containsKey("currentIrrigationWaterConsumption"))
  {
    float consumption = data["currentIrrigationWaterConsumption"].as<float>();
    Serial.println("[WATER] Current Consumption: " + String(consumption) + " L");
  }
}

// Callback cho cả Shared Attributes VÀ Telemetry updates
const std::array<Shared_Attribute_Callback, 1U> attributes_callbacks = {
    Shared_Attribute_Callback(processSharedAttributeUpdate)};

// Thêm callback cho Telemetry updates (từ Rule Chain)
void onTelemetryUpdate(const JsonObjectConst &data)
{
  if (data.containsKey("irrigationState"))
  {
    Serial.println("[TELEMETRY] Nhận irrigationState từ Rule Chain");

    // Chuyển đổi "ON"/"OFF" hoặc true/false
    bool newState = false;
    if (data["irrigationState"].is<bool>())
    {
      newState = data["irrigationState"].as<bool>();
    }
    else if (data["irrigationState"].is<const char *>())
    {
      String stateStr = data["irrigationState"].as<String>();
      newState = (stateStr == "ON");
    }

    if (newState != irrigationState)
    {
      irrigationState = newState;
      Serial.println("[TELEMETRY] Trạng thái tưới: " + String(irrigationState ? "ON" : "OFF"));

      switch1 = irrigationState;
      setRelayState(RELAY_1, switch1);

      if (tbSwitch.connected())
      {
        tbSwitch.sendTelemetryData("switch1", switch1);
      }

      if (irrigationState)
      {
        lastPulseCounterSent = millis();
        pulseCounter = 0;
      }
    }
  }
}

// ================================================================
//                      CÁC TASK KHÁC
// ================================================================

void sendPulseCounter()
{
  if (!irrigationState)
    return; // Chỉ gửi khi đang tưới

  unsigned long currentMillis = millis();
  if (currentMillis - lastPulseCounterSent >= PULSE_COUNTER_INTERVAL)
  {
    pulseCounter += PULSE_INCREMENT;
    if (tbWaterMeter.connected())
    {
      tbWaterMeter.sendTelemetryData("pulseCounter", pulseCounter);
      Serial.println("[WATER] Gửi xung: " + String(pulseCounter));
    }
    lastPulseCounterSent = currentMillis;
  }
}

// Task giám sát tưới (chỉ còn gửi xung)
void irrigationMonitorTask(void *pvParameters)
{
  (void)pvParameters;
  while (1)
  {
    sendPulseCounter();
    vTaskDelay(100 / portTICK_PERIOD_MS);
  }
}

void readDHT20(void *pvParameters)
{
  (void)pvParameters;
  while (1)
  {
    // Giả lập DHT20
    int status = dht20.read();

    if (status == DHT20_OK)
    {
      float temperature = dht20.getTemperature();
      float humidity = dht20.getHumidity();

      if (tbDHT20.connected())
        {
          tbDHT20.sendTelemetryData("temperature", temperature);
          tbDHT20.sendTelemetryData("humidity", humidity);
          Serial.println("[DHT20] Sent Temp: " + String(temperature) + " Hum: " + String(humidity));
        }
    else
    {
      // In lỗi để debug nếu không đọc được
      Serial.print("[DHT20] Error code: ");
      Serial.println(status);
    }
    vTaskDelay(20000 / portTICK_PERIOD_MS);
  }
}
}

// ================================================================
//                       RPC: Smart Switch
// ================================================================

RPC_Response RPC_SmartSwitch(const RPC_Data &data)
{
  String method = data["method"].as<String>();
  Serial.println("[RPC] " + method);

  int relayPin = -1;
  volatile bool *statePtr = nullptr;
  String telemKey = "";

  if (method == "setValueRelay1" || method == "getValueRelay1")
  {
    relayPin = RELAY_1;
    statePtr = &switch1;
    telemKey = "switch1";
  }
  else if (method == "setValueRelay2" || method == "getValueRelay2")
  {
    relayPin = RELAY_2;
    statePtr = &switch2;
    telemKey = "switch2";
  }
  else
  {
    return RPC_Response(NULL, false);
  }

  // GET
  if (method.startsWith("getValue"))
  {
    return RPC_Response(NULL, *statePtr);
  }

  // SET
  if (method.startsWith("setValue"))
  {
    bool newValue = data["params"].is<bool>()
                        ? data["params"].as<bool>()
                        : (data["params"].as<int>() != 0);
    *statePtr = newValue;
    if (relayPin != -1)
      setRelayState(relayPin, newValue);

    if (tbSwitch.connected())
    {
      tbSwitch.sendTelemetryData(telemKey.c_str(), newValue);
    }

    // Đồng bộ irrigationState khi set Relay1
    if (telemKey == "switch1")
    {
      bool newIrrigationState = newValue;
      if (newIrrigationState != irrigationState)
      {
        irrigationState = newIrrigationState;
        if (!irrigationState)
          pulseCounter = 0;
        Serial.println("[RPC] irrigationState = " + String(irrigationState ? "ON" : "OFF"));
      }
    }

    return RPC_Response(NULL, *statePtr);
  }

  return RPC_Response(NULL, false);
}

const std::array<RPC_Callback, 4U> callbacks = {
    RPC_Callback{"setValueRelay1", RPC_SmartSwitch},
    RPC_Callback{"getValueRelay1", RPC_SmartSwitch},
    RPC_Callback{"setValueRelay2", RPC_SmartSwitch},
    RPC_Callback{"getValueRelay2", RPC_SmartSwitch}};

// ================================================================
//                    SUBSCRIBE TASKS
// ================================================================

void subscribeRPCCallback(void *pvParameters)
{
  (void)pvParameters;
  while (true)
  {
    if (!RPCSubscribed && tbSwitch.connected())
    {
      Serial.println("[SWITCH] Subscribe RPC...");
      if (tbSwitch.RPC_Subscribe(callbacks.cbegin(), callbacks.cend()))
      {
        RPCSubscribed = true;
        Serial.println("[SWITCH] RPC ✅");
      }
    }
    vTaskDelay(7000 / portTICK_PERIOD_MS);
  }
}

void subscribeAttributesCallback(void *pvParameters)
{
  (void)pvParameters;
  while (true)
  {
    if (!SharedAttrSubscribed && tbSwitch.connected())
    {
      Serial.println("[SWITCH] Subscribe Shared Attributes...");
      if (tbSwitch.Shared_Attributes_Subscribe(attributes_callbacks.cbegin(), attributes_callbacks.cend()))
      {
        SharedAttrSubscribed = true;
        Serial.println("[SWITCH] Shared Attributes ✅");
      }
    }
    vTaskDelay(7000 / portTICK_PERIOD_MS);
  }
}

void connectToCoreIoT(void *pvParameters)
{
  (void)pvParameters;
  static bool rpcTaskCreated = false;
  static bool attrTaskCreated = false;

  while (true)
  {
    // Client #1: SWITCH (RPC + Shared Attributes)
    if (!tbSwitch.connected())
    {
      Serial.println("[SWITCH] Đang kết nối...");
      if (tbSwitch.connect(THINGSBOARD_SERVER, ACCESS_TOKEN_SWITCH, THINGSBOARD_PORT))
      {
        Serial.println("[SWITCH] Kết nối ✅");
        if (!rpcTaskCreated)
        {
          xTaskCreate(subscribeRPCCallback, "SubscribeRPC", 4096, NULL, 1, NULL);
          rpcTaskCreated = true;
        }
        if (!attrTaskCreated)
        {
          xTaskCreate(subscribeAttributesCallback, "SubscribeAttr", 4096, NULL, 1, NULL);
          attrTaskCreated = true;
        }
      }
      else
      {
        Serial.println("[SWITCH] Kết nối thất bại");
      }
    }

    // Client #2: DHT20
    if (!tbDHT20.connected())
    {
      Serial.println("[DHT20] Đang kết nối...");
      if (tbDHT20.connect(THINGSBOARD_SERVER, ACCESS_TOKEN_DHT20, THINGSBOARD_PORT))
      {
        Serial.println("[DHT20] Kết nối ✅");
      }
      else
      {
        Serial.println("[DHT20] Kết nối thất bại");
      }
    }

    // Client #3: WATER METER
    if (!tbWaterMeter.connected())
    {
      Serial.println("[WATER] Đang kết nối...");
      if (tbWaterMeter.connect(THINGSBOARD_SERVER, ACCESS_TOKEN_WATER_METER, THINGSBOARD_PORT))
      {
        Serial.println("[WATER] Kết nối ✅");
      }
      else
      {
        Serial.println("[WATER] Kết nối thất bại");
      }
    }

    vTaskDelay(60000 / portTICK_PERIOD_MS);
  }
}

void sendSwitchStatus(void *pvParameters)
{
  (void)pvParameters;
  static bool last1 = switch1;
  static bool last2 = switch2;

  while (1)
  {
    if (switch1 != last1)
    {
      Serial.println("[STATUS] Switch1 changed: " + String(switch1));
      setRelayState(RELAY_1, switch1);
      if (tbSwitch.connected())
        tbSwitch.sendTelemetryData("switch1", switch1);
      last1 = switch1;
    }

    if (switch2 != last2)
    {
      Serial.println("[STATUS] Switch2 changed: " + String(switch2));
      setRelayState(RELAY_2, switch2);
      if (tbSwitch.connected())
        tbSwitch.sendTelemetryData("switch2", switch2);
      last2 = switch2;
    }

    vTaskDelay(1000 / portTICK_PERIOD_MS);
  }
}

// ================================================================
//                       SETUP & LOOP
// ================================================================

void setup()
{
  Serial.begin(115200);
  delay(1000);

  Wire.begin(SDA_PIN, SCL_PIN);
  Serial.println("\n=== HỆ THỐNG TƯỚI THÔNG MINH ===");
  Serial.println("Lệnh Serial: r1 on/off, r2 on/off, status");

  initWiFi();
  setupRelays();
  setRelayState(RELAY_1, switch1);
  setRelayState(RELAY_2, switch2);

  xTaskCreate(reconnectWiFi, "ReconnectWiFi", 4096, NULL, 1, NULL);
  xTaskCreate(connectToCoreIoT, "ConnectCoreIoT", 4096, NULL, 1, NULL);
  xTaskCreate(readDHT20, "ReadDHT20", 4096, NULL, 1, NULL);
  xTaskCreate(sendSwitchStatus, "SendSwitchStatus", 4096, NULL, 1, NULL);
  xTaskCreate(irrigationMonitorTask, "IrrigationMonitor", 4096, NULL, 1, NULL);

  xTaskCreate(taskSensorBridge, "SensorBridge", 6144, NULL, 1, NULL); // Tăng stack lên cho an toàn vì xử lý String
  startOtaTask();

  Serial.println("=== KHỞI ĐỘNG XONG ===\n");
}

void loop()
{
  tbSwitch.loop();
  tbDHT20.loop();
  tbWaterMeter.loop();

  if (Serial.available() > 0)
  {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();

    if (cmd.equalsIgnoreCase("r1 on"))
    {
      switch1 = true;
      setRelayState(RELAY_1, switch1);
      if (tbSwitch.connected())
        tbSwitch.sendTelemetryData("switch1", switch1);
      Serial.println("[CMD] Relay1 -> ON");
    }
    else if (cmd.equalsIgnoreCase("r1 off"))
    {
      switch1 = false;
      setRelayState(RELAY_1, switch1);
      if (tbSwitch.connected())
        tbSwitch.sendTelemetryData("switch1", switch1);
      Serial.println("[CMD] Relay1 -> OFF");
    }
    else if (cmd.equalsIgnoreCase("r2 on"))
    {
      switch2 = true;
      setRelayState(RELAY_2, switch2);
      if (tbSwitch.connected())
        tbSwitch.sendTelemetryData("switch2", switch2);
      Serial.println("[CMD] Relay2 -> ON");
    }
    else if (cmd.equalsIgnoreCase("r2 off"))
    {
      switch2 = false;
      setRelayState(RELAY_2, switch2);
      if (tbSwitch.connected())
        tbSwitch.sendTelemetryData("switch2", switch2);
      Serial.println("[CMD] Relay2 -> OFF");
    }
    else if (cmd.startsWith("save "))
    {
      // Lệnh: save irrigationState true
      // Hoặc: save myAttribute 123
      int space1 = cmd.indexOf(' ');
      int space2 = cmd.indexOf(' ', space1 + 1);
      if (space2 > 0)
      {
        String key = cmd.substring(space1 + 1, space2);
        String value = cmd.substring(space2 + 1);

        if (tbSwitch.connected())
        {
          // Gửi attribute lên Server Scope
          if (value == "true" || value == "false")
          {
            tbSwitch.sendAttributeData(key.c_str(), value == "true");
          }
          else
          {
            tbSwitch.sendAttributeData(key.c_str(), value.toInt());
          }
          Serial.println("[SAVE] Attribute '" + key + "' = " + value);
        }
        else
        {
          Serial.println("[SAVE] Chưa kết nối!");
        }
      }
    }
    else if (cmd.startsWith("get "))
    {
      // Lệnh: get irrigationState
      // Hoặc: get myAttribute
      String key = cmd.substring(4);
      key.trim();

      if (tbSwitch.connected())
      {
        Serial.println("[GET] Request attribute: " + key);

        // Tạo callback để nhận kết quả
        const Attribute_Request_Callback getCallback([](const Shared_Attribute_Data &data)
                                                     {
          Serial.println("[GET] Nhận được:");
          for (auto it = data.begin(); it != data.end(); ++it) {
            Serial.print("  ");
            Serial.print(it->key().c_str());
            Serial.print(" = ");
            if (it->value().is<bool>()) {
              Serial.println(it->value().as<bool>() ? "true" : "false");
            } else if (it->value().is<int>()) {
              Serial.println(it->value().as<int>());
            } else if (it->value().is<const char*>()) {
              Serial.println(it->value().as<const char*>());
            }
          } });

        // Request tất cả Shared Attributes
        tbSwitch.Shared_Attributes_Request(getCallback);
      }
      else
      {
        Serial.println("[GET] Chưa kết nối!");
      }
    }
    else if (cmd == "status" || cmd == "?")
    {
      Serial.println("\n=== STATUS ===");
      Serial.println("Relay1: " + String(switch1));
      Serial.println("Relay2: " + String(switch2));
      Serial.println("Irrigation: " + String(irrigationState));
      Serial.println("Pulse: " + String(pulseCounter));
      Serial.println("Switch: " + String(tbSwitch.connected() ? "OK" : "X"));
      Serial.println("DHT20: " + String(tbDHT20.connected() ? "OK" : "X"));
      Serial.println("Water: " + String(tbWaterMeter.connected() ? "OK" : "X"));
      Serial.println("==============\n");
    }
  }

  delay(50);
}
