#include "getSensorData.h"

// ==== CẤU HÌNH TOKEN ====
const char TOKEN_RX[] = "DAKTMT_NHOM6";         // Token dùng để NHẬN RPC
const char TOKEN_TX[] = "TRAhGohg9JhacruzmL7r"; // Token dùng để GỬI Telemetry

// Server
extern const char THINGSBOARD_SERVER[] = "app.coreiot.io";
extern const uint16_t THINGSBOARD_PORT = 1883;
extern const uint16_t MAX_MESSAGE_SIZE = 2048;

// ==== KHỞI TẠO CLIENT ====
WiFiClient espClientRx;
Arduino_MQTT_Client mqttClientRx(espClientRx);
ThingsBoard tbRx(mqttClientRx, MAX_MESSAGE_SIZE, 16);

WiFiClient espClientTx;
Arduino_MQTT_Client mqttClientTx(espClientTx);
ThingsBoard tbTx(mqttClientTx, MAX_MESSAGE_SIZE, 16);

// ==== BIẾN TRUNG GIAN ====
volatile float received_light = 0;
volatile float received_soil_moisture = 0;
volatile bool newDataReady = false;

// ==== HÀM XỬ LÝ RPC (Receiver) ====
RPC_Response processDataRPC(const RPC_Data &data)
{
    String payload = data;
    Serial.println("\n[BRIDGE-RPC] Received Payload: " + payload);

    char buf[256];
    payload.toCharArray(buf, sizeof(buf));

    float values[13];
    int index = 0;

    char *token = strtok(buf, "_");
    while (token != NULL && index < 13)
    {
        values[index++] = atof(token);
        token = strtok(NULL, "_");
    }

    if (index > 7)
    {
        received_light = values[4];
        received_soil_moisture = values[7];

        Serial.printf("[BRIDGE-LOG] Light: %.2f | Soil Moisture: %.2f\n", received_light, received_soil_moisture);
        newDataReady = true;
    }
    else
    {
        Serial.println("[BRIDGE-ERR] Data format error!");
    }

    return RPC_Response(NULL, true);
}

// Danh sách Callback RPC
const std::array<RPC_Callback, 1U> bridgeCallbacks = {
    RPC_Callback{"data", processDataRPC}};

// ==== TASK CHÍNH (BRIDGE) ====
void taskSensorBridge(void *pvParameters)
{
    (void)pvParameters;
    Serial.println("[BRIDGE] Task Started...");

    bool subscribed = false;

    while (true)
    {
        // Kiểm tra WiFi
        if (WiFi.status() == WL_CONNECTED)
        {
            // --- 1. KẾT NỐI CLIENT NHẬN (RX) ---
            if (!tbRx.connected())
            {
                Serial.println("[BRIDGE-RX] Connecting to Gateway Token...");
                if (tbRx.connect(THINGSBOARD_SERVER, TOKEN_RX, THINGSBOARD_PORT))
                {
                    Serial.println("[BRIDGE-RX] Connected ✅");
                    subscribed = false; // Reset cờ để buộc subscribe lại
                }
                else
                {
                    Serial.println("[BRIDGE-RX] Connect Failed");
                    vTaskDelay(2000 / portTICK_PERIOD_MS);
                }
            }

            // --- 2. KẾT NỐI CLIENT GỬI (TX) ---
            if (!tbTx.connected())
            {
                if (tbTx.connect(THINGSBOARD_SERVER, TOKEN_TX, THINGSBOARD_PORT))
                {
                    Serial.println("[BRIDGE-TX] Connected ✅");
                }
            }

            // --- 3. ĐĂNG KÝ RPC (ĐÃ SỬA LỖI) ---
            if (tbRx.connected() && !subscribed)
            {
                Serial.println("[BRIDGE-RX] Subscribing...");

                // === SỬA LỖI TẠI ĐÂY ===
                // Hàm này không nhận tham số, nó sẽ xóa sạch mọi RPC cũ
                tbRx.RPC_Unsubscribe();
                // ========================

                if (tbRx.RPC_Subscribe(bridgeCallbacks.cbegin(), bridgeCallbacks.cend()))
                {
                    Serial.println("[BRIDGE-RX] RPC Subscribed 'data' ✅");
                    subscribed = true;
                }
                else
                {
                    Serial.println("[BRIDGE-RX] Subscribe Failed (Retrying...)");
                }
            }

            // --- 4. DUY TRÌ KẾT NỐI ---
            if (tbRx.connected())
                tbRx.loop();
            if (tbTx.connected())
                tbTx.loop();

            // --- 5. GỬI DỮ LIỆU ---
            if (newDataReady)
            {
                if (tbTx.connected())
                {
                    Serial.println("[BRIDGE-TX] Sending Telemetry...");
                    tbTx.sendTelemetryData("light", received_light);
                    tbTx.sendTelemetryData("soil_moisture", received_soil_moisture);
                    Serial.println("[BRIDGE-TX] Sent Done ✅");
                    newDataReady = false;
                }
                else
                {
                    Serial.println("[BRIDGE-TX] Not connected!");
                }
            }
        }
        else
        {
            Serial.println("[BRIDGE] WiFi Lost! Waiting...");
            vTaskDelay(2000 / portTICK_PERIOD_MS);
        }

        vTaskDelay(10 / portTICK_PERIOD_MS);
    }
}