# Firmware authentication on the ESP32

The experiment tested whether `esp32-b` could detect a firmware change before connecting to the MQTT broker. Two trials compared the original application with a modified build while keeping the authentication file (`fw.sig`) unchanged.

## Experimental setup

The Arduino IDE compiled `mqtt_lab.ino` and uploaded the application to an ESP32 connected over `COM5`. The [firmware signing script](lab/sign_firmware.py) generated `fw.sig` from the same `mqtt_lab.ino.bin` file, using firmware version `1`. The file contained 12 bytes of metadata and a 32-byte HMAC-SHA256 tag.

At startup, [`mqtt_verif.ino`](lab/mqtt_lab/mqtt_verif.ino) computed a tag over the stored metadata and the application bytes read from flash. It then compared this tag with the one in `fw.sig`. With `FW_ENFORCE` set to `1`, the sketch could proceed to Wi-Fi initialization only if the tags matched.

The Arduino Serial Monitor was closed to release `COM5`. The following PowerShell variables were used to run `esptool` 5.3.1 from the `lab` directory.

```powershell
$port = "COM5"
$esp = "$env:LOCALAPPDATA\Arduino15\packages\esp32\tools\esptool_py\5.3.1\esptool.exe"
$build = "$env:LOCALAPPDATA\arduino\sketches\86EF9EA28BB53522843F2C46A536E317"
```

## Verification of the partition table and application

Before the first trial, `esptool` compared the partition table at `0x8000` and the application at `0x10000` with the corresponding Arduino build files. This established which application was on the board when the signature was written.

```powershell
& $esp --chip esp32 --port $port verify-flash 0x8000 "$build\mqtt_lab.ino.partitions.bin" 0x10000 "$build\mqtt_lab.ino.bin"
```

## Signature storage in flash

The `spiffs` entry in `partitions.csv` placed the start of the data partition at `0x290000`. The sketch used this partition as raw storage and read the first 44 bytes directly. The following command erased the first 4 KB sector and wrote `fw.sig` at that address.

```powershell
& $esp --chip esp32 --port $port write-flash 0x290000 .\fw.sig
```

## Trial 1 — Original firmware and matching signature

### Partition table and application (`verify-flash`)

Both checks returned `Verification successful (digest matched).` The 3,072-byte partition table and the 924,448-byte application in flash matched the local build files.

```text
esptool v5.3.1
Connected to ESP32 on COM5:
Chip type:          ESP32-D0WD-V3 (revision v3.0)
Features:           Wi-Fi, BT, Dual Core + LP Core, 240MHz, Vref calibration in eFuse, Coding Scheme None
Crystal frequency:  40MHz
MAC:                34:86:5d:fc:67:24

Stub flasher running.

Configuring flash size...
Verifying 0xc00 (3072) bytes at 0x00008000 in flash against 'C:\Users\skayf\AppData\Local\arduino\sketches\86EF9EA28BB53522843F2C46A536E317\mqtt_lab.ino.partitions.bin'...
Verification successful (digest matched).
Verifying 0xe1b20 (924448) bytes at 0x00010000 in flash against 'C:\Users\skayf\AppData\Local\arduino\sketches\86EF9EA28BB53522843F2C46A536E317\mqtt_lab.ino.bin'...
Verification successful (digest matched).

Hard resetting via RTS pin...
```

### Signature upload (`write-flash`)

`esptool` wrote all 44 bytes in 1.5 seconds and verified that the stored bytes matched `fw.sig`. The sketch performed the HMAC check separately after reset.

```text
esptool v5.3.1
Connected to ESP32 on COM5:
Chip type:          ESP32-D0WD-V3 (revision v3.0)
Features:           Wi-Fi, BT, Dual Core + LP Core, 240MHz, Vref calibration in eFuse, Coding Scheme None
Warning: Detected crystal freq 41.01 MHz is quite different to normalized freq 40 MHz. Unsupported crystal in use?
Crystal frequency:  40MHz
MAC:                34:86:5d:fc:67:24

Stub flasher running.

Configuring flash size...
Flash will be erased from 0x00290000 to 0x00290fff...
Note: Cannot compress file '.\fw.sig' more than the original size, will flash uncompressed. Compressed size 55 bytes >= uncompressed 44 bytes.
Wrote 44 bytes at 0x00290000 in 1.5 seconds (0.2 kbit/s).
Hash of data verified.

Hard resetting via RTS pin...
```

### Serial Monitor after reset

The Serial Monitor was reopened at **9600 baud** and the ESP32 was reset. The sketch **accepted the original firmware in 215 ms**. It then connected to the MQTT broker and reported a new DHT11 reading.

```text
21:11:57.966 -> [...]BOOT: verifying application image...
21:11:58.400 ->   running app at 0x010000, signature partition at 0x290000
21:11:58.545 ->   image: 924448 bytes, version 1
21:11:58.609 ->   verification took 215 ms
21:11:58.609 -> SECURE BOOT: Firmware verified!
21:11:58.641 -> Device ID: esp32-b
21:11:58.674 -> Security mode: SECURE
21:11:58.785 -> Provisioned keys match NVS
21:11:58.817 -> Counters : TX starts after 4500, RX last accepted 0
21:11:58.849 -> Connexion au Wi-Fi...
21:12:03.324 -> Connecte au broker MQTT
21:12:03.827 -> DHT11 : 20 C, 64 %
```

## Trial 2 — Modified firmware and unchanged signature

For the second trial, the sketch was modified, recompiled and uploaded to the same ESP32. The original `fw.sig` remained at `0x290000`. After reset, the sketch rejected the modified firmware. It reported a tag mismatch and halted before Wi-Fi initialization.

```text
21:16:01.940 -> [...]BOOT: verifying application image...
21:16:09.379 ->   running app at 0x010000, signature partition at 0x290000
21:16:09.556 ->   image: 924448 bytes, version 1
21:16:09.588 ->   tag MISMATCH: image or fw.sig was modified
21:16:09.621 ->   verification took 215 ms
21:16:09.653 -> SECURE BOOT: Verification failed!
```

Both logs reported version `1` and an image length of 924,448 bytes because the sketch read those values from the unchanged `fw.sig` file. The HMAC calculation also covered the application bytes in flash. Changing those bytes produced a different tag, so only the original build reached the MQTT broker.
