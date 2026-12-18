// config.h - усі налаштування метеостанції в одному місці
#pragma once

#define FW_VERSION "1.0.0"
#define STATION_ID "alk43-ws01"

// ---- Wi-Fi ----
// Wokwi-GUEST - відкрита мережа симулятора Wokwi; для реального пристрою вкажіть свою мережу
#define WIFI_SSID "Wokwi-GUEST"
#define WIFI_PASS ""

// ---- MQTT ----
// Структура тем з завдання (weather_station/...) розміщена під унікальним префіксом студента,
// щоб не перетинатися з іншими на публічному брокері.
#define MQTT_HOST "broker.hivemq.com"
#define MQTT_PORT 1883
#define TOPIC_ROOT "alk43/weather_station"
#define MQTT_KEEPALIVE_S 15
#define MQTT_BACKOFF_MIN_MS 1000UL
#define MQTT_BACKOFF_MAX_MS 60000UL
#define HEARTBEAT_PERIOD_MS 30000UL

// ---- Піни ----
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_MQ135 34      // ADC1
#define PIN_ANEMOMETER 32 // ADC1, потенціометр імітує анемометр
#define PIN_BATTERY 35    // ADC1, дільник напруги 1:2

// ---- Датчики ----
#define BME280_ADDR 0x76
#define BH1750_ADDR 0x23
#define SAMPLE_PERIOD_MS 1000UL   // період внутрішньої вибірки (для фільтрації)
#define HISTORY_STEP_S 10         // крок запису в історію
#define HISTORY_LEN 360           // 360 x 10 c = 1 година
#define WIND_MAX_MS 30.0f         // повний хід потенціометра = 30 м/с
#define MQ_LOAD_KOHM 10.0f
#define MQ_VREF_MV 3300.0f
#define STALE_SAMPLES 600         // стільки однакових вибірок поспіль = "stale"

// ---- Значення за замовчуванням для конфігурації ----
#define DEFAULT_INTERVAL_S 10
#define MIN_INTERVAL_S 2
#define MAX_INTERVAL_S 3600
#define DEFAULT_LOCATION "Kyiv"
#define DEFAULT_MQ_R0 76.63f

// ---- BLE ----
// Демонстраційний PIN для навчальної роботи; у реальному пристрої PIN має бути унікальним
#define BLE_PIN 123456
#define BLE_NAME "WeatherStation-alk43"

// ---- REST ----
#define HTTP_PORT 80
#define RATE_LIMIT_BURST 20       // максимум запитів "про запас" на клієнта
#define RATE_LIMIT_PER_SEC 5      // відновлення токенів за секунду
