#ifndef OTA_H
#define OTA_H

#include <Arduino.h>
#include <ThingsBoard.h>
#include <Arduino_ESP32_Updater.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ==== CẤU HÌNH FIRMWARE ====
extern const char FIRMWARE_TITLE[];
extern const char FIRMWARE_VERSION[];

// ==== KHAI BÁO HÀM ====
// Hàm khởi chạy Task OTA (gọi trong setup() của main.cpp)
void startOtaTask();

// Biến trạng thái để các task khác biết có đang OTA không (để tạm dừng gửi data)
extern bool otaInProgress;

#endif