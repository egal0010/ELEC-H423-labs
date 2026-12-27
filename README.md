# ELEC-H423-labs

This repository contains the ELEC-H423 lab on securing MQTT communication between two ESP32 boards.

The system collects temperature and humidity readings, displays the data on a computer, and relays button presses from one board to the other board's LED. It also allows several MQTT message-security modes to be compared and tests firmware authentication at startup.

## Where to find information

| Resource | Contents |
|---|---|
| [`lab/setup.md`](lab/setup.md) | Complete installation, configuration, execution, and demonstration guide |
| [`lab/results_secure_boot.md`](lab/results_secure_boot.md) | Experimental results for firmware authentication: trials, commands, and serial output |
| [`lab/mqtt_lab/mqtt_lab.ino`](lab/mqtt_lab/mqtt_lab.ino) | Main firmware for both ESP32 boards: Wi-Fi, MQTT, DHT11 sensor, button, LED, and security modes |
| [`lab/mqtt_lab/mqtt_verif.ino`](lab/mqtt_lab/mqtt_verif.ino) | Software-based firmware verification at startup |
| [`lab/mqtt_lab/firmware_signature.h`](lab/mqtt_lab/firmware_signature.h) | Firmware signing key and verification policy |
| [`lab/data_real_time.py`](lab/data_real_time.py) | Python server: MQTT reception, real-time plots, and button-to-LED relay |
| [`lab/key_manager.py`](lab/key_manager.py) | Generation of master, AES, and HMAC keys and key derivation |
| [`lab/sign_firmware.py`](lab/sign_firmware.py) | Creation of the ESP32 binary's `fw.sig` signature |
| [`lab/requirements.txt`](lab/requirements.txt) | Python dependencies for the lab |

## Lab content

- Required hardware: two ESP32 boards, two DHT11 sensors, two push buttons, and two LEDs.
- Mosquitto broker setup on Windows, Linux, or macOS.
- Key generation and installation on the boards and server.
- Firmware compilation, signing, and flashing on each board.
- Python server startup and MQTT traffic capture with Wireshark.
- Comparison of four security modes: `NONE`, `COUNTER`, `HMAC`, and `SECURE`.
- Software test of firmware authentication before Wi-Fi and MQTT initialization.

## Quick start

The step-by-step guide is [`lab/setup.md`](lab/setup.md). It includes:

- hardware and software requirements in **Requirements** and **Hardware**;
- Mosquitto broker installation in **Mosquitto broker setup**;
- key and firmware preparation in **Python setup and key generation** and **Configure, build, sign and flash each ESP32**;
- system startup in **Run the system**;
- MQTT mode demonstrations in **Demonstration of the security modes**;
- firmware verification demonstrations in **Demonstration of firmware authentication**;
- common problems in **Troubleshooting**.

> **Warning:** The `master_key.json`, `*_keys.json`, `*_counter.txt`, and `fw.sig` files are generated locally and must not be published or used outside a lab environment.
