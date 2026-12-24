# Gas Leak Valve Shut-off

Closes a gas valve with a servo and sounds an alarm when an MQ-5 sensor detects gas.

**Board:** ESP32 Dev Module

## Photos

![Gas Leak Valve Shut-off photo](images/photo.png)

## Circuit diagram

![Gas Leak Valve Shut-off circuit diagram](images/circuit.png)

## How it works

- The gas reading is filtered to avoid false alarms.
- When gas is detected, the servo closes the valve and the buzzer and LED turn on.
- An OLED shows the state, and readings are sent to a web server.

## Wiring

| Part | Part pin | GPIO |
|---|---|---|
| MQ-5 gas sensor | Analog out | 33 |
| Valve servo | Signal | 14 |
| Buzzer | + | 27 |
| LED | + | 23 |
| OLED 128x64 | SDA | 21 |
| OLED 128x64 | SCL | 22 |

Also connect power and ground for every part.

## Libraries

Use the esp32 board package by Espressif, version 3.x.

Install these from the Arduino Library Manager:

- U8g2
- ESP32Servo

## Setup

1. Open [`gas-leak-valve-shutoff.ino`](gas-leak-valve-shutoff.ino) in the Arduino IDE and choose the board.
2. Replace these values in the code with your own:
   - `YOUR_WIFI_NAME`
   - `YOUR_WIFI_PASSWORD`
   - `YOUR_API_KEY`
   - `http://YOUR_SERVER/post-esp-data.php`
   - `YOUR_LOCATION`
3. Upload the sketch and open the Serial Monitor to check that it starts.

## Notes

- This is a prototype, not a certified gas alarm.
