# ELECH423 — Setup checklist
## Run the code
- Check requirements.txt and make sure that everything is installed properly.
- Configure the WiFi and Ip in the ino file.
- Generate fresh keys using:
```
python key_manager.py --init-master-key
python key_manager.py --provision esp32-a --out esp32-a_keys.json
python key_manager.py --provision esp32-b --out esp32-b_keys.json
```
- Change the PROVISION_AES_B64 and PROVISION_HMAC_B64 with the current keys depending on the ESP32. 
- Run the code with : (can replace secure with either "none", "counter", "hmac" or "secure")
  ```
  python data_real_time.py --mode secure
  ```
- Note that for every change with --mode, you need to change the value of SECURITY_MODE in the .ino file
## Demonstration pipeline
- Capture MQTT traffic with Wireshark (filter : ```tcp.port == 1883```
### Replay protection
- Run with mode = none
- Show that everything is readable
- Replay a captured message and show that the server accepts it
```mosquitto_pub -h localhost -t esp32/esp32-a/temperature -m "plaintext" ```

(for me, it works with .\mosquitto_pub.exe -h localhost -t "esp32/esp32-a/temperature" -m "plaintext")

### Integrity protection
- Run with mode = counter
- Show that replay attacks don't work anymore
- Modify the payload (+ increase the counter) without recompiling the hash and show that the server accepts it
```mosquitto_pub -h localhost -t esp32/esp32-a/temperature -m "counter|plaintext" ```
### Complete protection
- Run with mode = hmac
- Show that the payload modification don't work anymore but that you can still read the payloads
- Run with mode = secure
- Show that you can't even read the payloads anymore

## Firmware authentication (bonus)
The project also includes firmware authentication using HMAC-SHA256 to simulate secure boot without physical or irreversible modifications to the firmware.
Generate the firmware key
```
python3 sign_firmware.py --emit-header
```
Copy the generated FW_HMAC_KEY[32] declaration into firmware_signature.h, replacing the zero-filled placeholder.
Compile and generate the authentication file
Compile the Arduino sketch (mqtt_lab.ino).
Locate the resulting application .bin file.
Generate the detached authentication file:
```
python3 sign_firmware.py mqtt_lab.ino.bin fw.sig --version 1
```
Replace mqtt_lab.ino.bin with the actual application binary filename.

## Flashing
Flash the application firmware normally.
Write fw.sig to the beginning of the designated SPIFFS data partition.
Check the partition table and address before flashing. The partition is used as raw storage, not as a SPIFFS filesystem.
Every time the application firmware changes, generate a new fw.sig.

## Testing
Boot with the matching firmware and fw.sig: verification should succeed.
Flash a different valid firmware without generating a matching fw.sig: verification should fail and halt the application.
