# EC-Meter with Temperature Compensation (ESP8266)

This project turns an **ESP8266** into a web-enabled **electrical conductivity (EC) meter** with:

- automatic temperature compensation using a **DS18B20** sensor,
- user-guided low/high calibration with standard solutions,
- a web interface showing real-time readings,
- support for serving HTML/CSS/JS from the ESP8266 filesystem via LittleFS.

---

## Hardware

### Required components

- ESP8266 board (NodeMCU, Wemos D1 Mini, etc.)
  - [Aliexpress](https://de.aliexpress.com/item/1005006235653025.html?spm=a2g0o.order_list.order_list_main.36.24aa1802iY2hkn&gatewayAdapt=glo2deu)
- EC probe (e.g. DJS-1) with suitable analog interface circuit (e.g. EC V2.1)
  - [Aliexpress](https://de.aliexpress.com/item/1005003479288815.html?spm=a2g0o.order_list.order_list_main.142.65d61802C3yYov&gatewayAdapt=glo2deu)
- DS18B20 temperature sensor
  - [Aliexpress](https://de.aliexpress.com/item/1005006090368473.html?spm=a2g0o.order_list.order_list_main.17.65d61802C3yYov&gatewayAdapt=glo2deu)
- Jumper wires 

<img src="images/DJS-1_probe.png" alt="DJS-1 EC probe" width="400">

*DJS-1 EC probe*

### Wiring

**DS18B20**

Connect directly to EC V2.1:

- VCC → VCC
- GND → GND
- DATA → T1

The board has an internal pull-up resistor that is required for the temperature probe.

**EC V2.1**

Connect to the ESP8266:

- A0 → A0
- T1 → D1 (GPIO5)
- GND → GND
- VCC → 5V

<img src="images/connections.png" alt="Wiring connections" width="400">

*Wiring connections*

<img src="images/ESP8266.png" alt="ESP8266 connections" width="400">

*ESP8266 connections*

### Case

I designed a case that can be 3D printed that holds both boards and secures the temperature sensor with a cable clamp. 

<img src="images/case_assembled.png" alt="Assembled Case" width="400">

*Assembled Case*

<img src="images/case.png" alt="Case" width="400">

*Case and Lid*

<img src="images/case_connections.png" alt="Connections" width="400">

*Connection for Probe and Cable Clamp of Temperature Sensor*

The design files can be found in the `/designs` folder. `.stl` files can be printed directly. `.f3d` files can be opened and modified in Fusion360.

The EC board is secured using M3 heat inserts and M3 screws. The ESP8266 does not have any screw holes and needs to be squeezed into position.

<img src="images/case_electronics.png" alt="Case Electronics" width="400">

*Case Electronics*

---

## Software Requirements

### Arduino IDE

- Arduino IDE
- ESP8266 board support installed via Boards Manager

Boards Manager URL:
```
http://arduino.esp8266.com/stable/package_esp8266com_index.json
```

### Required Libraries

Install via Library Manager:

- ESP8266WiFi
- ESP8266WebServer
- LittleFS
- OneWire
- DallasTemperature

---

## Files and Folder Structure

```
ec_meter/
├── ec_meter.ino          # Main firmware
├── secrets.h             # Contains WiFi credentials
├── data/                 # Files uploaded to LittleFS
│   ├── index.html
│   ├── script.js
│   └── style.css
└── README.md
```

All files inside the `data/` folder are uploaded to the ESP8266 flash and served by the web server.

### secrets.h

This file contains the following:

```
#pragma once

#define WIFI_SSID     "your_ssid"
#define WIFI_PASSWORD "your_password"
```

---

## Uploading the Firmware

1. Open `ec_meter.ino` in Arduino IDE
2. Select the correct board and COM port
3. Click **Upload**

---

## Uploading the Web Files (LittleFS)

The web interface files **must be uploaded separately** using LittleFS.

### Arduino IDE 1.8.x

1. Install the **ESP8266 LittleFS Data Upload** tool
2. Restart Arduino IDE
3. Close the Serial Monitor
4. Select:
   ```
   Tools → ESP8266 LittleFS Data Upload
   ```

### Arduino IDE 2.x

1. Install the LittleFS upload plugin
2. Restart Arduino IDE
3. Close the Serial Monitor
4. Press **F1**
5. Run:
   ```
   Upload LittleFS to Pico/ESP8266/ESP32
   ```

If the Serial Monitor is open, the upload will fail.

---

## How the System Works

### Signal Flow

```
ADC (A0) → voltage samples → averaged voltage → EC (current temperature) → EC at 25 °C
```

- The ADC (A0) is sampled at a fixed interval (25 ms).
- Each raw ADC reading is immediately converted to a voltage value.
- The most recent 480 voltage samples are stored in a circular buffer.
- An averaged voltage value is continuously computed from this buffer.
- Calibration curves map the **averaged voltage → EC at the current temperature**.
- Temperature compensation converts EC at the current temperature to **EC at 25 °C**.

### Temperature Compensation

A linear temperature coefficient is used:

```
EC25 = ECt / (1 + α × (T − 25))
```

Where:
- EC25 = EC normalized to 25 °C
- ECt = EC at current temperature
- α ≈ 0.02 (used throughout this project)
- T = measured temperature (°C)

Both **actual EC** and **EC25** are displayed in the UI.

---

## Calibration Concept

Calibration is performed using **fixed EC standard buttons**
(e.g. 84 µS/cm, 1413 µS/cm, 2763 µS/cm, 4098 µS/cm, 6700 µS/cm, 12880 µS/cm).

The firmware uses a **dual-range calibration model**:

- a **low EC range**
- a **high EC range**

Each range is calibrated independently using **three calibration points**.
A linear curve is fitted separately for the low and high ranges.

### Important principles

- All standard solution values are defined at **25 °C (EC25)**.
- During calibration:
  - The button value (EC25) is converted to **EC at the current temperature**
  - The converted EC value is stored together with the averaged voltage
- This produces calibration points of the form:
```
voltage → EC at current temperature
```

### Curve fitting

- Low-range calibration points are used to compute a linear fit:
```
EC = mLow × voltage + bLow
```
- High-range calibration points are used to compute:
```
EC = mHigh × voltage + bHigh
```
- A hysteresis-based switching mechanism selects the active range during measurement.

### During measurement

1. Averaged voltage is converted to **EC at current temperature** using the active calibration curve.
2. Temperature compensation converts this value to **EC25**.
3. Both values are made available to the web interface.

Calibration temperature and measurement temperature **do not need to match**.

### Calibration solutions

The EC meter uses in total 6 calibration solutions:

- 84 µS/cm (can be bought)
- 1413 µS/cm - 10 mM KCl (can be bought)
- 2763 µS/cm - 20 mM (needs to be prepared)
- 4098 µS/cm - 30 mM (needs to be prepared)
- 6700 µS/cm - 50 mM (needs to be prepared)
- 12880 µS/cm - 100 mM KCl (can be bought)

Solutions that cannot be acquired can easily be prepared using the 100 mM KCl solution and deionised or distilled water. 

- 2763 µS/cm - 20 mM: 4 parts water, 1 parts 100 mM KCl
- 4098 µS/cm - 30 mM: 7 parts water, 3 parts 100 mM KCl
- 6700 µS/cm - 50 mM: 1 part water, 1 part 100 mM KCl

**Importantly** EC does not linearly correlate with KCl concentration. The indicated EC values correspond to literature values.

---

## Web Interface

The ESP8266 hosts a small web server that provides:

- Live EC readings
- EC normalized to 25 °C
- Temperature display
- Calibration buttons

The JavaScript periodically fetches `/ec` and parses the returned values.

---

## API Endpoints

- `/ec`  
  Returns voltage, temperature, EC at current temperature, and EC25

- `/temp`  
  Returns temperature only

- `/record`  
  Records a calibration point

- `/calibrate`  
  Fits the low / high calibration curves

---

## Notes

- ADC scaling is set for a 3.2 V reference (adjust in code if needed)
- All EC values are in **µS/cm**
- DS18B20 uses standard OneWire timing and is non-blocking
- EC measurements are non-blocking
- LittleFS upload must be repeated whenever web files change

---