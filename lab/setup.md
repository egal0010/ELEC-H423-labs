# ELECH423 — Setup checklist

Check requirements.txt and make sure that everything is installed properly.
Configure the WiFi and Ip in the ino file.
Generate fresh keys using:
"""
python3 key_manager.py --init-master-key
python3 key_manager.py --provision esp32-a --out esp32-a_keys.json
python3 key_manager.py --provision esp32-b --out esp32-b_keys.json
"""
Change the PROVISION_AES_B64 and PROVISION_HMAC_B64 with the current keys depending on the ESP32. 
