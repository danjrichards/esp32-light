#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <Adafruit_NeoPixel.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"

namespace {
constexpr int PWM_FREQUENCY = 5000;
constexpr int PWM_RESOLUTION = 8;
constexpr int BRIGHTNESS_STEP = 8;
constexpr unsigned long SWITCH_DEBOUNCE_MS = 30;
constexpr unsigned long TIMER_MAX_SECONDS = 24UL * 60 * 60;

struct LightState {
  bool on = false;
  uint8_t brightness = 128;
  uint8_t red = 255;
  uint8_t green = 255;
  uint8_t blue = 255;

  bool rgbOn = false;
  uint8_t rgbBrightness = 128;
  uint8_t rgbRed = 255;
  uint8_t rgbGreen = 255;
  uint8_t rgbBlue = 255;

  bool timerActive = false;
  uint32_t timerEndMs = 0;
  uint32_t timerTotalSeconds = 0;
};

LightState state;
Adafruit_NeoPixel ring(RING_LED_COUNT, RING_PIN, NEO_GRB + NEO_KHZ800);
WebServer server(80);
bool filesystemReady = false;

void updateOutputs() {
  const uint8_t rgbColors[] = {state.rgbRed, state.rgbGreen, state.rgbBlue};
  for (int channel = 0; channel < 3; ++channel) {
    uint8_t value = state.rgbOn
        ? (static_cast<uint16_t>(rgbColors[channel]) * state.rgbBrightness / 255)
        : 0;
    uint8_t duty = RGB_ACTIVE_LOW ? 255 - value : value;
    ledcWrite(channel, duty);
  }
  Serial.printf("[RGB] on=%d bri=%d | R=%d G=%d B=%d | Duty ch0(R)=%d ch1(G)=%d ch2(B)=%d\n",
                state.rgbOn, state.rgbBrightness,
                state.rgbRed, state.rgbGreen, state.rgbBlue,
                RGB_ACTIVE_LOW ? 255 - (state.rgbOn ? (state.rgbRed * state.rgbBrightness / 255) : 0) : (state.rgbOn ? (state.rgbRed * state.rgbBrightness / 255) : 0),
                RGB_ACTIVE_LOW ? 255 - (state.rgbOn ? (state.rgbGreen * state.rgbBrightness / 255) : 0) : (state.rgbOn ? (state.rgbGreen * state.rgbBrightness / 255) : 0),
                RGB_ACTIVE_LOW ? 255 - (state.rgbOn ? (state.rgbBlue * state.rgbBrightness / 255) : 0) : (state.rgbOn ? (state.rgbBlue * state.rgbBrightness / 255) : 0));

  ring.setBrightness(state.on ? state.brightness : 0);
  ring.fill(ring.Color(state.red, state.green, state.blue));
  ring.show();
}

void cancelTimer() {
  if (!state.timerActive) return;
  state.timerActive = false;
  state.timerEndMs = 0;
  state.timerTotalSeconds = 0;
  Serial.println("[TIMER] Cancelled");
}

uint32_t timerRemainingSeconds() {
  if (!state.timerActive) return 0;
  const int32_t remainingMs = static_cast<int32_t>(state.timerEndMs - millis());
  return remainingMs > 0 ? (static_cast<uint32_t>(remainingMs) + 999) / 1000 : 0;
}

void startTimer(uint32_t seconds) {
  state.timerTotalSeconds = seconds;
  state.timerEndMs = millis() + seconds * 1000UL;
  state.timerActive = true;
  state.on = true;
  updateOutputs();
  Serial.printf("[TIMER] Started: %lu s\n", static_cast<unsigned long>(seconds));
}

void updateTimer() {
  if (!state.timerActive) return;
  if (static_cast<int32_t>(state.timerEndMs - millis()) > 0) return;
  state.timerActive = false;
  state.timerEndMs = 0;
  state.timerTotalSeconds = 0;
  state.on = false;
  updateOutputs();
  Serial.println("[TIMER] Expired; light off");
}

void sendState() {
  StaticJsonDocument<384> document;
  document["on"] = state.on;
  document["brightness"] = state.brightness;
  char color[8];
  snprintf(color, sizeof(color), "#%02x%02x%02x", state.red, state.green, state.blue);
  document["color"] = color;
  document["rgbOn"] = state.rgbOn;
  document["rgbBrightness"] = state.rgbBrightness;
  char rgbColor[8];
  snprintf(rgbColor, sizeof(rgbColor), "#%02x%02x%02x", state.rgbRed, state.rgbGreen, state.rgbBlue);
  document["rgbColor"] = rgbColor;
  document["timerActive"] = state.timerActive;
  document["timerRemaining"] = timerRemainingSeconds();
  document["timerTotal"] = state.timerTotalSeconds;
  String response;
  serializeJson(document, response);
  server.send(200, "application/json", response);
}

void sendError(int status, const char* message) {
  StaticJsonDocument<128> document;
  document["error"] = message;
  String response;
  serializeJson(document, response);
  server.send(status, "application/json", response);
}

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseColor(const char* color, uint8_t& r, uint8_t& g, uint8_t& b) {
  if (strlen(color) != 7 || color[0] != '#') return false;
  uint8_t values[3];
  for (int i = 0; i < 3; ++i) {
    int high = hexDigit(color[1 + i * 2]);
    int low = hexDigit(color[2 + i * 2]);
    if (high < 0 || low < 0) return false;
    values[i] = high * 16 + low;
  }
  r = values[0];
  g = values[1];
  b = values[2];
  return true;
}

void handleUpdate() {
  if (server.arg("plain").length() > 512) {
    sendError(413, "Request body is too large");
    return;
  }
  StaticJsonDocument<512> document;
  DeserializationError error = deserializeJson(document, server.arg("plain"));
  if (error || !document.is<JsonObject>()) {
    sendError(400, "Expected a JSON object");
    return;
  }

  LightState next = state;
  bool powerChanged = false;
  long timerSeconds = -1;
  for (JsonPair field : document.as<JsonObject>()) {
    const char* key = field.key().c_str();
    JsonVariant value = field.value();
    if (strcmp(key, "on") == 0) {
      if (!value.is<bool>()) {
        sendError(400, "on must be a boolean");
        return;
      }
      next.on = value.as<bool>();
      powerChanged = true;
    } else if (strcmp(key, "brightness") == 0) {
      if (!value.is<int>() || value.as<int>() < 1 || value.as<int>() > 255) {
        sendError(400, "brightness must be an integer from 1 to 255");
        return;
      }
      next.brightness = value.as<int>();
    } else if (strcmp(key, "color") == 0) {
      if (!value.is<const char*>() || !parseColor(value.as<const char*>(), next.red, next.green, next.blue)) {
        sendError(400, "color must be a string in #RRGGBB format");
        return;
      }
    } else if (strcmp(key, "rgbOn") == 0) {
      if (!value.is<bool>()) {
        sendError(400, "rgbOn must be a boolean");
        return;
      }
      next.rgbOn = value.as<bool>();
    } else if (strcmp(key, "rgbBrightness") == 0) {
      if (!value.is<int>() || value.as<int>() < 1 || value.as<int>() > 255) {
        sendError(400, "rgbBrightness must be an integer from 1 to 255");
        return;
      }
      next.rgbBrightness = value.as<int>();
    } else if (strcmp(key, "rgbColor") == 0) {
      if (!value.is<const char*>() || !parseColor(value.as<const char*>(), next.rgbRed, next.rgbGreen, next.rgbBlue)) {
        sendError(400, "rgbColor must be a string in #RRGGBB format");
        return;
      }
    } else if (strcmp(key, "timerSeconds") == 0) {
      if (!value.is<long>() || value.as<long>() < 0 || value.as<long>() > static_cast<long>(TIMER_MAX_SECONDS)) {
        sendError(400, "timerSeconds must be an integer from 0 to 86400");
        return;
      }
      timerSeconds = value.as<long>();
    } else {
      sendError(400, "Unknown state field");
      return;
    }
  }
  state = next;
  if (timerSeconds >= 0) {
    if (timerSeconds == 0) {
      cancelTimer();
    } else {
      startTimer(static_cast<uint32_t>(timerSeconds));
    }
  } else if (powerChanged) {
    cancelTimer();
  }
  updateOutputs();
  sendState();
}

void handleRoot() {
  if (!filesystemReady) {
    server.send(503, "text/plain", "LittleFS is unavailable");
    return;
  }
  File page = LittleFS.open("/index.html", "r");
  if (!page) {
    server.send(404, "text/plain", "index.html not found; upload the LittleFS image");
    return;
  }
  server.streamFile(page, "text/html");
  page.close();
}

const char FAVICON_SVG[] PROGMEM =
    R"rawliteral(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32"><g stroke="#FFB703" stroke-width="1.8" stroke-linecap="round"><line x1="16" y1="2" x2="16" y2="4.5"/><line x1="6" y1="6" x2="8" y2="8"/><line x1="26" y1="6" x2="24" y2="8"/><line x1="2" y1="14" x2="4.5" y2="14"/><line x1="30" y1="14" x2="27.5" y2="14"/></g><path d="M10 22h12v5a2 2 0 0 1-2 2h-8a2 2 0 0 1-2-2z" fill="#3D405B"/><circle cx="16" cy="25.5" r="1.6" fill="#F4A261"/><path d="M5 21C5 9 10 5 16 5s11 4 11 16z" fill="#F4A261"/><path d="M7 20C7 11 11 7 16 7s9 4 9 13z" fill="#FFE3A8"/><path d="M10 16C9 13 12 9 15 8" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round" fill="none" opacity="0.8"/><ellipse cx="16" cy="21" rx="11" ry="2.5" fill="#F4A261"/><ellipse cx="16" cy="20.5" rx="9.5" ry="1.8" fill="#FFE3A8"/></svg>)rawliteral";

void setupServer() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, sendState);
  server.on("/api/state", HTTP_PUT, handleUpdate);
  server.on("/favicon.ico", HTTP_GET, []() {
    server.send_P(200, "image/svg+xml", FAVICON_SVG);
  });
  server.on("/favicon.svg", HTTP_GET, []() {
    server.send_P(200, "image/svg+xml", FAVICON_SVG);
  });
  server.onNotFound([]() { sendError(404, "Not found"); });
}

void updateEncoder() {
  // Accumulate quadrature transitions until a complete detent is reached.
  static const int8_t transitions[] = {
      0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  static uint8_t previous = (digitalRead(ENCODER_A_PIN) << 1) | digitalRead(ENCODER_B_PIN);
  static int8_t movement = 0;
  uint8_t current = (digitalRead(ENCODER_A_PIN) << 1) | digitalRead(ENCODER_B_PIN);
  if (current != previous) {
    int8_t step = transitions[(previous << 2) | current];
    movement += step;
    Serial.printf("[ENCODER] Pin transition: A=%d B=%d (step=%d, movement=%d)\n",
                  (current >> 1) & 1, current & 1, step, movement);
    previous = current;
  }
  if (movement >= 4 || movement <= -4) {
    int change = movement > 0 ? BRIGHTNESS_STEP : -BRIGHTNESS_STEP;
    state.brightness = constrain(static_cast<int>(state.brightness) + change, 1, 255);
    Serial.printf("[ENCODER] Detent reached! change=%d, brightness=%u, light=%s\n",
                  change, state.brightness, state.on ? "ON" : "OFF");
    movement = 0;
    updateOutputs();
  }
}

void updateEncoderSwitch() {
  static bool lastReading = digitalRead(ENCODER_SW_PIN);
  static bool stableReading = lastReading;
  static unsigned long lastChange = 0;
  bool reading = digitalRead(ENCODER_SW_PIN);
  if (reading != lastReading) {
    lastChange = millis();
    lastReading = reading;
    Serial.printf("[SWITCH] Pin raw change: %d\n", reading);
  }
  if (reading != stableReading && millis() - lastChange >= SWITCH_DEBOUNCE_MS) {
    stableReading = reading;
    Serial.printf("[SWITCH] Debounced: %s (GPIO %d)\n",
                  stableReading == LOW ? "PRESSED (LOW)" : "RELEASED (HIGH)", ENCODER_SW_PIN);
    if (stableReading == LOW) {
      state.on = !state.on;
      cancelTimer();
      Serial.printf("[SWITCH] Light toggled to %s\n", state.on ? "ON" : "OFF");
      updateOutputs();
    }
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(ENCODER_A_PIN, INPUT_PULLUP);
  pinMode(ENCODER_B_PIN, INPUT_PULLUP);
  pinMode(ENCODER_SW_PIN, INPUT_PULLUP);
  Serial.printf("[INIT] Encoder pins configured: A(GPIO %d)=%d, B(GPIO %d)=%d, SW(GPIO %d)=%d\n",
                ENCODER_A_PIN, digitalRead(ENCODER_A_PIN),
                ENCODER_B_PIN, digitalRead(ENCODER_B_PIN),
                ENCODER_SW_PIN, digitalRead(ENCODER_SW_PIN));

  const int pins[] = {RGB_RED_PIN, RGB_GREEN_PIN, RGB_BLUE_PIN};
  for (int channel = 0; channel < 3; ++channel) {
    pinMode(pins[channel], OUTPUT);
    ledcSetup(channel, PWM_FREQUENCY, PWM_RESOLUTION);
    ledcAttachPin(pins[channel], channel);
  }
  ring.begin();
  updateOutputs();

  filesystemReady = LittleFS.begin(false);
  if (!filesystemReady) Serial.println("LittleFS mount failed; upload the filesystem image.");

  if (strlen(WIFI_SSID) == 0) {
    Serial.println("Wi-Fi is not configured; see include/wifi_credentials.example.h.");
  } else {
    WiFi.mode(WIFI_STA);
    WiFi.setTxPower(WIFI_POWER_8_5dBm); // Prevents brownout/RF distortion on ESP32-C3
    // diagnostics
    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
      Serial.printf("Wi-Fi disconnect reason: %u\n", info.wifi_sta_disconnected.reason);
    }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    WiFi.setSleep(false);
    Serial.println("Connecting to Wi-Fi...");
  }
  setupServer();
}

void loop() {
  updateEncoder();
  updateEncoderSwitch();
  updateTimer();
  server.handleClient();
  ArduinoOTA.handle();

  static unsigned long lastPinReport = 0;
  if (millis() - lastPinReport >= 2000) {
    lastPinReport = millis();
    Serial.printf("[POLL] A(GPIO%d)=%d B(GPIO%d)=%d SW(GPIO%d)=%d | Light=%s Brightness=%d\n",
                  ENCODER_A_PIN, digitalRead(ENCODER_A_PIN),
                  ENCODER_B_PIN, digitalRead(ENCODER_B_PIN),
                  ENCODER_SW_PIN, digitalRead(ENCODER_SW_PIN),
                  state.on ? "ON" : "OFF", state.brightness);
  }

  static wl_status_t previousStatus = WL_IDLE_STATUS;
  static bool mdnsStarted = false;
  wl_status_t status = WiFi.status();
  if (status != previousStatus) {
    previousStatus = status;
    if (status == WL_CONNECTED) {
      server.begin();
      Serial.print("Connected. Open http://");
      Serial.println(WiFi.localIP());
      if (!mdnsStarted) {
        if (MDNS.begin("bright")) {
          mdnsStarted = true;
          Serial.println("mDNS ready: http://bright.local");
        } else {
          MDNS.end();
          Serial.println("mDNS failed to start; use the IP address above.");
        }
      }
      ArduinoOTA.setHostname("bright");
      ArduinoOTA.begin();
    } else if (strlen(WIFI_SSID) != 0) {
      if (mdnsStarted) {
        MDNS.end();
        mdnsStarted = false;
      }
      Serial.printf("Wi-Fi status: %d\n", status);
    }
  }
}
