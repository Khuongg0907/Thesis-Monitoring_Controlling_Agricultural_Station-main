#include "ota.h"

// ==== LIÊN KẾT VỚI MAIN.CPP ====
// Lấy đối tượng tbSwitch từ main.cpp sang để sử dụng
extern ThingsBoard tbSwitch;

// Tên này phải trùng với tên trong mục "OTA Updates" trên ThingsBoard
const char FIRMWARE_TITLE[] = "ESP32_SmartAgri_Control";
const char FIRMWARE_VERSION[] = "1.0.5";

// ==== TRẠNG THÁI TOÀN CỤC ====
bool otaInProgress = false;
static TaskHandle_t otaTaskHandle = nullptr;
static bool subscribed = false;

// ==== CALLBACKS ====

// 1. Tiến trình OTA (Progress)
void otaProgressCallback(const size_t &current, const size_t &total)
{
    float percent = (float)current / total * 100.0f;
    // Chỉ in mỗi 10% để đỡ spam Serial
    static int lastPercent = 0;
    if ((int)percent >= lastPercent + 10)
    {
        Serial.printf("[OTA] Downloading... %.1f%%\n", percent);
        lastPercent = (int)percent;
    }
}

// 2. Kết thúc OTA (End)
void otaEndCallback(const bool &success)
{
    otaInProgress = false;
    if (success)
    {
        Serial.println("\n[OTA] Update successful! Restarting...");
        delay(1000);
        ESP.restart();
    }
    else
    {
        Serial.println("\n[OTA] Update failed!");
    }
}

// ==== TASK OTA ====
void otaTask(void *pvParameters)
{
    Serial.println("[OTA] Task Started (Waiting for connection...)");

    // Khởi tạo Updater của ESP32
    static Arduino_ESP32_Updater updater;

    // Thứ tự đúng theo thư viện: Progress -> End -> Title -> Version -> Updater
    static const OTA_Update_Callback otaCb(
        otaProgressCallback, // 1. Hàm callback tiến trình
        otaEndCallback,      // 2. Hàm callback kết thúc
        FIRMWARE_TITLE,      // 3. Tên Firmware
        FIRMWARE_VERSION,    // 4. Phiên bản
        &updater             // 5. Đối tượng Updater
    );

    const unsigned long CHECK_INTERVAL = 60000;

    while (true)
    {
        // Chỉ thực hiện khi tbSwitch (Relay control) đã kết nối
        if (tbSwitch.connected())
        {

            // Nếu chưa đăng ký nhận thông tin Firmware, hãy đăng ký
            if (!subscribed)
            {
                Serial.println("[OTA] Subscribing to Firmware Updates...");

                // Subscribe_Firmware_Update sẽ tự động lắng nghe lệnh từ Server
                if (tbSwitch.Subscribe_Firmware_Update(otaCb))
                {
                    subscribed = true;
                    Serial.println("[OTA] Subscribe ✅. Current Version: " + String(FIRMWARE_VERSION));

                    // Gửi version hiện tại lên server để đồng bộ
                    tbSwitch.sendAttributeData("currentFirmwareTitle", FIRMWARE_TITLE);
                    tbSwitch.sendAttributeData("currentFirmwareVersion", FIRMWARE_VERSION);
                }
                else
                {
                    Serial.println("[OTA] Subscribe Failed (Retrying in 5s...)");
                    vTaskDelay(5000 / portTICK_PERIOD_MS);
                    continue;
                }
            }
        }
        else
        {
            // Nếu mất kết nối, reset cờ subscribe
            if (subscribed)
            {
                subscribed = false;
                Serial.println("[OTA] Lost connection, waiting...");
            }
        }

        // Task delay để nhường CPU
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }

    vTaskDelete(NULL);
}

// ==== HÀM KHỞI CHẠY ====
void startOtaTask()
{
    if (otaTaskHandle != nullptr)
        return; // Đã chạy rồi

    xTaskCreatePinnedToCore(
        otaTask,
        "OTA_Task",
        8192, // Stack size (8KB là đủ cho OTA đơn giản)
        NULL,
        1, // Priority thấp
        &otaTaskHandle,
        0 // Chạy Core 0
    );
}