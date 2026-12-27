# ELEC-H423 — Securing MQTT communication on two ESP32 boards

Two ESP32 boards publish DHT11 temperature/humidity readings to a laptop over MQTT. The laptop runs a Mosquitto broker and a Python server that plots the data and relays each board's button to the other board's LED. The project compares four message-security modes (`NONE`, `COUNTER`, `HMAC`, `SECURE`) and adds a firmware-authentication check at boot (a software simulation of secure boot).

> **Lab use only.** The broker allows anonymous access, and keys are compiled into the firmware. Never commit or submit `master_key.json`, `*_keys.json`, `*_counter.txt` or `fw.sig`.

## Contents

1. [Repository layout](#1-repository-layout)
2. [Requirements](#2-requirements)
3. [Hardware](#3-hardware)
4. [Mosquitto broker setup](#4-mosquitto-broker-setup)
5. [Python setup and key generation](#5-python-setup-and-key-generation)
6. [Configure, build, sign and flash each ESP32](#6-configure-build-sign-and-flash-each-esp32)
7. [Run the system](#7-run-the-system)
8. [Demonstration of the security modes](#8-demonstration-of-the-security-modes)
9. [Demonstration of firmware authentication](#9-demonstration-of-firmware-authentication)
10. [Troubleshooting](#10-troubleshooting)

---

## 1. Repository layout

```
lab/
├── data_real_time.py        Python server: MQTT subscriber, live plots, LED relay
├── key_manager.py           Master key + HKDF derivation of device and firmware keys
├── sign_firmware.py         Creates fw.sig (HMAC of the application image)
├── requirements.txt
└── mqtt_lab/                Arduino sketch folder (the folder name must match mqtt_lab.ino)
    ├── mqtt_lab.ino         Main firmware: Wi-Fi, MQTT, sensors, security modes
    ├── mqtt_verif.ino       Firmware check performed at boot
    └── firmware_signature.h Firmware key and verification policy
```

Run every command in this document from the `lab/` folder unless stated otherwise. Generated key and counter files are written next to the scripts.

## 2. Requirements

**Laptop**

- Python 3.9 or newer, with the packages from `requirements.txt` (`paho-mqtt` 2.x, `matplotlib`, `pycryptodome`). On Linux, matplotlib also needs `python3-tk`.
- [Mosquitto](https://mosquitto.org/download/) (broker and command-line clients).
- [Wireshark](https://www.wireshark.org/) for the traffic-capture demonstrations.
- [Arduino IDE](https://www.arduino.cc/en/software) with the **esp32 board package by Espressif** (tested with a 3.x release, which bundles esptool 5.x) and the libraries **DHT11** and **PubSubClient** (Library Manager).

**Network**

- The laptop and both ESP32 boards must be on the same **2.4 GHz** Wi-Fi network (ESP32 does not support 5 GHz), without client isolation. A phone hotspot or home router works; some campus networks block device-to-device traffic.

## 3. Hardware

For each of the two boards:

| Component | ESP32 pin | Notes |
|---|---|---|
| DHT11 data | GPIO 26 | About 5 kΩ pull-up to 3.3 V |
| Push button | GPIO 27 | Internal pull-down enabled in firmware |
| LED | GPIO 33 | With a series resistor |

## 4. Mosquitto broker setup

### Windows

**4.1 Allow remote connections.** Mosquitto 2.x only accepts local connections by default. Open `mosquitto.conf` (in `C:\Program Files\Mosquitto`) **as administrator**: search for "Notepad" in the Start menu and press **Ctrl+Shift+Enter**, then open the file. Add these two lines at the end and save:

```
listener 1883
allow_anonymous true
```

**4.2 Open the firewall.** Either use the graphical interface: *Windows Defender Firewall with Advanced Security* → *Inbound Rules* → *New Rule* → *Port* → *TCP* → *Specific local ports: 1883* → *Allow the connection* (tick every network profile you use; home Wi-Fi is often classified as "Public"). Or run once in an administrator PowerShell:

```powershell
netsh advfirewall firewall add rule name="Mosquitto MQTT 1883" dir=in action=allow protocol=TCP localport=1883
```

**4.3 Restart the broker** (administrator PowerShell) so it reads the new configuration:

```powershell
net stop mosquitto
net start mosquitto
```

To see every connection in a console instead, stop the service and run `.\mosquitto.exe -c mosquitto.conf -v` from `C:\Program Files\Mosquitto`.

**4.4 Test the broker.** Open an administrator PowerShell, `cd "C:\Program Files\Mosquitto"` (or add that folder to your `PATH` to drop the `.\` prefix), and use two windows:

```powershell
# Window 1: listen to everything the project uses
.\mosquitto_sub.exe -h localhost -t "esp32/#" -v

# Window 2: publish a test message; it must appear in window 1
.\mosquitto_pub.exe -h localhost -t "esp32/test" -m "hello"
```

**4.5 Find the laptop's IP address.** Run `ipconfig` and note the IPv4 address of the Wi-Fi adapter. It goes into the firmware (`brokerIp`) in step 6.

### Linux / macOS

- Linux: `sudo apt install mosquitto mosquitto-clients`, create `/etc/mosquitto/conf.d/lab.conf` containing the two lines from 4.1, then `sudo systemctl restart mosquitto`. If `ufw` is active: `sudo ufw allow 1883/tcp`.
- macOS: `brew install mosquitto`, add the two lines to the `mosquitto.conf` shown by `brew info mosquitto`, then `brew services restart mosquitto`.
- Use `mosquitto_sub` / `mosquitto_pub` without the `.\` prefix, and `ip a` / `ifconfig` to find the IP address.

## 5. Python setup and key generation

```
pip install -r requirements.txt

python key_manager.py --init-master-key
python key_manager.py --provision esp32-a --out esp32-a_keys.json
python key_manager.py --provision esp32-b --out esp32-b_keys.json
python sign_firmware.py --emit-header
```

- `master_key.json` is the 256-bit master key. It stays on the laptop and is never copied to a board. The script refuses to overwrite existing key files.
- Each `esp32-x_keys.json` contains that board's AES-128 key and HMAC-SHA256 key (Base64). The server reads these files in `HMAC` and `SECURE` modes; they must stay next to `data_real_time.py`.
- `sign_firmware.py --emit-header` prints a `FW_HMAC_KEY[32]` declaration: the firmware-authentication key, derived from the same master key but cryptographically separated from the MQTT keys.

## 6. Configure, build, sign and flash each ESP32

Both boards run the same code with different settings, so **steps 6.1 to 6.5 are done once per board** (each board gets its own build and its own `fw.sig`). Start with `esp32-a`.

**6.1 Edit the sketch** (`mqtt_lab/mqtt_lab.ino`):

- `DEVICE_ID`: `"esp32-a"` or `"esp32-b"`.
- `wifiSsid`, `wifiPassword`, `brokerIp` (the laptop IP from step 4.5).
- `PROVISION_AES_B64` and `PROVISION_HMAC_B64`: copy `aes_key_b64` and `hmac_key_b64` from **that board's** `esp32-x_keys.json`.
- Security mode (default `MODE_SECURE`). To select another mode, add one line above the `#ifndef SECURITY_MODE` line: `#define SECURITY_MODE MODE_HMAC` (or `MODE_NONE`, `MODE_COUNTER`). It must match `--mode` on the server (step 7).

**6.2 Edit `mqtt_lab/firmware_signature.h`:** replace the all-zero `FW_HMAC_KEY` placeholder with the declaration printed by `python sign_firmware.py --emit-header`. The same key is used for both boards.

**6.3 Arduino IDE settings** (*Tools* menu):

- Board: **ESP32 Dev Module**.
- Partition Scheme: **Default 4MB with spiffs**. The firmware reads `fw.sig` from the `spiffs` partition.
- Erase All Flash Before Sketch Upload: **Disabled** (otherwise `fw.sig`, the keys and the counters are wiped on every upload).
- Serial Monitor baud rate: **9600**.

**6.4 Compile and upload** the sketch (*Upload*). On the very first upload the board will print `SECURE BOOT: Verification failed!` and halt, because `fw.sig` does not exist yet. This is expected.

**6.5 Sign and flash `fw.sig`.**

1. Locate the compiled **application** binary `mqtt_lab.ino.bin` (not the `.merged.bin`/bootloader one). With Arduino IDE 2 it is in the build folder, for example `%LOCALAPPDATA%\arduino\sketches\<hash>\mqtt_lab.ino.bin` on Windows, or use *Sketch → Export Compiled Binary*.
2. Generate the authentication file:

   ```
   python sign_firmware.py mqtt_lab.ino.bin fw.sig --version 1
   ```

   (Pass the full path to the `.bin`. Use a different output name per board, e.g. `fw_a.sig` and `fw_b.sig`.)
3. Close the Arduino Serial Monitor (it holds the COM port), then write the file to the start of the `spiffs` partition. The default scheme places it at `0x290000`; the board prints the exact address at boot (`signature partition at 0x...`).

   ```
   esptool --chip esp32 --port COM5 write-flash 0x290000 fw.sig
   ```

   `esptool` is bundled with the ESP32 package (Windows: `%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\<version>\esptool.exe`) or can be installed with `pip install esptool`. Use your own port (`COMx`, `/dev/ttyUSB0`...). Older esptool versions spell the command `write_flash`.
4. Reset the board. The Serial Monitor must show `SECURE BOOT: Firmware verified!`, followed by the connection to Wi-Fi and the broker.

**6.6 Repeat 6.1 to 6.5 for the second board** (change `DEVICE_ID` and the two provisioning keys, rebuild, sign, flash).

> **Important:** `fw.sig` authenticates one exact binary. After **any** change to the sketch or its header (including a mode change, a key, or the Wi-Fi settings) you must recompile, re-sign and re-flash `fw.sig`, or the board will halt with `tag MISMATCH`.
>
> To switch modes for the demonstrations in section 8 without re-signing each time, set `#define FW_ENFORCE 0` in `firmware_signature.h`. The check still runs and prints its result but no longer halts the board. Set it back to `1` and re-sign for the firmware demonstration in section 9.

## 7. Run the system

1. Make sure the Mosquitto broker is running (step 4).
2. Start the server, using the same mode as the firmware:

   ```
   python data_real_time.py --mode secure
   ```

   Allowed modes: `none`, `counter`, `hmac`, `secure` (default `secure`; the `SECURITY_MODE` environment variable is also read).
3. Power the boards. A plot window opens with one temperature and one humidity trace per board, updated every 5 seconds. Pressing the button on one board switches the LED on the other.

Expected server output:

```
Security mode: SECURE
Subscribed to esp32/esp32-a/temperature
...
esp32/esp32-a/temperature : 12.3s : 21.00
Button 1 : esp32-a -> esp32-b
```

Invalid messages are printed as `REJECTED: ...` and never stop the server.

## 8. Demonstration of the security modes

Both boards, the firmware and the server must use the **same mode**. Change the mode in the firmware (step 6.1), reflash the board (with `FW_ENFORCE 0` or a new `fw.sig`), and restart the server with the matching `--mode`.

**Capturing traffic with Wireshark.** Capture on the laptop's **Wi-Fi adapter** (that is where the ESP32 traffic passes) with the display filter `tcp.port == 1883`. Use *Follow → TCP Stream*, or inspect the payload of the MQTT *Publish Message* packets. Messages sent with `mosquitto_pub` from the laptop travel over the loopback interface (Npcap Loopback Adapter) instead.

**Injecting messages.** Use `mosquitto_pub` (PowerShell: `.\mosquitto_pub.exe` from the Mosquitto folder). Keep the quotes. `N` is the last counter accepted from `esp32-a`: read it from the payload of a captured message, or from `esp32-a_last_counter.txt` next to the server. Each board sends about two messages every 5 seconds, so inject quickly and with a small increment (`N+1`); a counter far ahead of the board's own makes the server reject the real board until it catches up.

### 8.1 `NONE`: readable payloads and successful replay

- Server: `--mode none`. Wireshark shows the payload in clear text, for example `esp32/esp32-a/temperature` with payload `23`.
- Replay or forge a message; the server accepts it and the value appears on the plot:

  ```
  mosquitto_pub -h localhost -t "esp32/esp32-a/temperature" -m "23"
  ```

- The same works for the button: `-t "esp32/esp32-a/button" -m "1"` switches the LED of `esp32-b` on without anyone pressing a button.

### 8.2 `COUNTER`: replay rejected, tampering still possible

- Server: `--mode counter`. Payloads look like `42|23` (counter, value).
- Replay a captured message unchanged (`-m "42|23"`): the server prints `REJECTED: replayed counter`.
- Modify the value **and** increase the counter; the server accepts it, because the counter is not authenticated:

  ```
  mosquitto_pub -h localhost -t "esp32/esp32-a/temperature" -m "43|99"
  ```

### 8.3 `HMAC`: tampering rejected, payload still readable

- Server: `--mode hmac`. Payloads look like `42|23|<Base64 tag>`; the value is still readable in Wireshark.
- Replaying a captured message is rejected (replayed counter).
- Changing the value, even with a higher counter and the old tag, is rejected: `REJECTED: invalid HMAC`.

  ```
  mosquitto_pub -h localhost -t "esp32/esp32-a/temperature" -m "43|99|<tag copied from a captured message>"
  ```

### 8.4 `SECURE`: encrypted payloads

- Server: `--mode secure` (default). Payloads look like `42|<IV>|<ciphertext>|<tag>` (Base64); the value cannot be read in Wireshark.
- Replay of a captured message: rejected (replayed counter).
- Change one character of the ciphertext or the tag: rejected (`invalid HMAC`), and the message is never decrypted.

## 9. Demonstration of firmware authentication

Prerequisite: the board is flashed with a build and its matching `fw.sig` (step 6), with `FW_ENFORCE 1`. Open the Serial Monitor at 9600 baud and reset the board.

**9.1 Matching firmware and `fw.sig`.** The check passes and the board continues to Wi-Fi and MQTT (about 200 ms for the check):

```
SECURE BOOT: verifying application image...
  running app at 0x010000, signature partition at 0x290000
  image: 924448 bytes, version 1
  verification took 215 ms
SECURE BOOT: Firmware verified!
```

**9.2 Modified firmware, unchanged `fw.sig`.** Change anything in the sketch (for example a `Serial.println` text), recompile and upload from the IDE **without** re-signing. The board halts before initialising Wi-Fi:

```
SECURE BOOT: verifying application image...
  running app at 0x010000, signature partition at 0x290000
  image: 924448 bytes, version 1
  tag MISMATCH: image or fw.sig was modified
SECURE BOOT: Verification failed!
```

To recover, re-sign the new binary and flash the new `fw.sig` (step 6.5).

**9.3 Missing signature (optional).** Erase the signature sector, then reset: the board reports `no signature file found (bad magic)` and halts.

```
esptool --chip esp32 --port COM5 erase-region 0x290000 0x1000
```

Limitation (also discussed in the report): this is a software-level simulation. The verification code and its key are part of the application being verified, so an attacker who can replace the whole firmware could remove the check or extract the key. Hardware-backed secure boot (eFuse-held key digest, signed bootloader) is not enabled because it is irreversible.

A recorded run of 9.1 and 9.2 is in [`result_secure_boot.md`](results_secure_boot.md).
