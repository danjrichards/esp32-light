# Programmable Desk Light

An Arduino/PlatformIO firmware and web controller for an ESP32-C3 programmable desk light. Features:
- Rotary encoder with push button to adjust brightness and toggle power.
- 12-pixel WS2812 addressable LED ring.
- Discrete RGB LED with independent power, brightness, and color control.
- LittleFS web application with twilight gradient styling, glassmorphic UI, responsive controls, and 6 favorite color & brightness preset stores.
- Custom dome lamp favicon and real-time synchronized status.
- Multicast DNS discovery at `http://bright.local`.

## Hardware Pinout

The default configuration targets the ESP32-C3 (e.g., ESP32-C3-DevKitM-1 or ESP32-C3 SuperMini). Pins can be modified in `include/config.h`:

| Function | GPIO | Notes |
| --- | ---: | --- |
| Encoder CLK (A) | 5 | Internal pullup |
| Encoder DT (B) | 6 | Internal pullup |
| Encoder Switch (SW) | 7 | Internal pullup |
| RGB Red | 0 | 100Ω resistor |
| RGB Green | 2 | 34Ω resistor (2× 68Ω parallel) |
| RGB Blue | 1 | 34Ω resistor (2× 68Ω parallel) |
| Addressable Ring Data | 3 | WS2812B NeoPixel ring (12 LEDs) |

*Note: For a Common Anode RGB LED (longest leg connected to 3.3V), `RGB_ACTIVE_LOW` is set to `true` in `include/config.h`.*

## Build and Upload

1. Install [PlatformIO](https://platformio.org/install - `brew install platformio`)
2. Copy `include/wifi_credentials.example.h` to `include/wifi_credentials.h` and supply your 2.4 GHz Wi-Fi credentials (this file is git-ignored).
3. Build and upload firmware:
   ```sh
   pio run -t upload
   ```
4. Upload the web assets to LittleFS:
   ```sh
   pio run -t uploadfs
   ```
5. Open the serial monitor (115200 baud)
    ```sh
    pio device monitor -p /dev/cu.usbmodem3101 -b 115200
    ```
Browse to [http://bright.local](http://bright.local).

## JSON API

### `GET /api/state`
Returns the current state of both the addressable ring and the discrete RGB LED:
```json
{
  "on": true,
  "brightness": 128,
  "color": "#ffd166",
  "rgbOn": false,
  "rgbBrightness": 128,
  "rgbColor": "#ff0000",
  "timerActive": true,
  "timerRemaining": 1234,
  "timerTotal": 1800
}
```

`timerRemaining` is seconds left (rounded up); `timerTotal` is the duration that was set.

### `PUT /api/state`
Accepts a JSON object containing any subset of:
- `on` (boolean)
- `brightness` (integer 1–255)
- `color` (string `#RRGGBB`)
- `rgbOn` (boolean)
- `rgbBrightness` (integer 1–255)
- `rgbColor` (string `#RRGGBB`)
- `timerSeconds` (integer 0–86400; `0` cancels, any other value starts a countdown and turns the light on)

Example:
```sh
curl -X PUT http://bright.local/api/state \
  -H 'Content-Type: application/json' \
  -d '{"on": true, "brightness": 200, "color": "#ff5964"}'
```
