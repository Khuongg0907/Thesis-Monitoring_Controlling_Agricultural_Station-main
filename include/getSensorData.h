#ifndef GET_SENSOR_DATA_H
#define GET_SENSOR_DATA_H

#include <Arduino.h>
#include <ThingsBoard.h>
#include <Arduino_MQTT_Client.h>
#include <WiFi.h>

// Khai báo Task để main.cpp có thể gọi
void taskSensorBridge(void *pvParameters);

#endif