# notes on the programmable light

- Initial prompt:
Please initialise a project in this directory for a programmable desk light. It will run on an ESP32-C3 using PlatformIO. There will be a rotary encoder for input, and outputs are an RGB LED and a ring of 12 addressable LEDs.
I plan to store anindex.html file (with vanilla CSS/JS) on the ESP32-C3's flash storage using LittleFS.
The web page will talk to the C++ code via a simple JSON API.

I want the code to register and respond to the URL `http://bright.local` via Multicast DNS.

- initial install
```sh
brew install platformio
pio run -t upload
```

- update web page only
```sh
pio run -t uploadfs
```

- view logs
```sh
pio device monitor -p /dev/cu.usbmodem3101 -b 115200
```