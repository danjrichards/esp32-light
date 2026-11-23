#pragma once

// Change these to match your board and wiring.
constexpr int ENCODER_A_PIN = 5;
constexpr int ENCODER_B_PIN = 6;
constexpr int ENCODER_SW_PIN = 7;
constexpr int RGB_RED_PIN = 0;
constexpr int RGB_GREEN_PIN = 2;
constexpr int RGB_BLUE_PIN = 1;
constexpr int RING_PIN = 3;
constexpr int RING_LED_COUNT = 12;

// Set to true for an RGB LED circuit whose PWM inputs are active low (e.g. Common Anode to 3.3V).
constexpr bool RGB_ACTIVE_LOW = true;

// Copy wifi_credentials.example.h to wifi_credentials.h and edit it.
#if __has_include("wifi_credentials.h")
#include "wifi_credentials.h"
#else
#define WIFI_SSID ""
#define WIFI_PASSWORD ""
#endif
