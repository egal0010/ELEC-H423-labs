#include <DHT11.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <mbedtls/aes.h>
#include <mbedtls/base64.h>
#include <mbedtls/md.h>
#include <esp_system.h>
#include "firmware_signature.h"

bool verifyFirmwareSignature();
// ---------- Security mode ----------
// Must match SECURITY_MODE in the Python server ("none" / "counter" / "hmac" / "secure").
// Change it, then reflash BOTH ESP32s.
#define MODE_NONE 0     // plaintext, no counter, no HMAC
#define MODE_COUNTER 1  // plaintext + counter
#define MODE_HMAC 2     // plaintext + counter + HMAC-SHA256
#define MODE_SECURE 3   // counter + IV + AES-128-CBC + HMAC-SHA256

#ifndef SECURITY_MODE
#define SECURITY_MODE MODE_SECURE  // default
#endif

#if SECURITY_MODE < MODE_NONE || SECURITY_MODE > MODE_SECURE
#error "Invalid SECURITY_MODE"
#endif

const bool USES_COUNTER = (SECURITY_MODE != MODE_NONE);
const char *SECURITY_MODE_NAME =
    SECURITY_MODE == MODE_NONE ? "NONE" :
    SECURITY_MODE == MODE_COUNTER ? "COUNTER" :
    SECURITY_MODE == MODE_HMAC ? "HMAC" : "SECURE";

// ---------- Wi-Fi / MQTT ----------
const char *wifiSsid = "PROPRE A CHACUN";
const char *wifiPassword = "PROPRE A CHACUN";
const char *brokerIp = "PROPRE A CHACUN";

#define PRINT_KEYS_ON_BOOT 0
#define DEVICE_ID "esp32-b"

// ---------- Hardware ----------
DHT11 dht11(26);
const int buttonPin = 27;
const int ledPin = 33;

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
Preferences prefs;

// ---------- Identity & topics (built in setup from the MAC address) ----------
char deviceId[16];
char tempTopic[48];
char humTopic[48];
char buttonTopic[48];
char ledTopic[48];

// ---------- Crypto constants ----------
const char *PROVISION_AES_B64 = "fknjDWsalSfC41rbNlh6mQ==";
const char *PROVISION_HMAC_B64 = "mWmTIs06u6mtDO5C10g+FksdSemapP6JgKSLhXtQCrE=";

const size_t AES_KEY_SIZE = 16;
const size_t HMAC_KEY_SIZE = 32;
const size_t IV_SIZE = 16;
const size_t BLOCK_SIZE = 16;
const size_t TAG_SIZE = 32;

const size_t MAX_PLAINTEXT = 47;
const size_t MAX_CIPHERTEXT = 48;
const size_t MSG_BUF_SIZE = 256;
const size_t SIGNED_BUF_SIZE = 320;

const char *DIR_TX = "device-to-server";
const char *DIR_RX = "server-to-device";

uint8_t AES_KEY[AES_KEY_SIZE];
uint8_t HMAC_KEY[HMAC_KEY_SIZE];

// RX : messages reçus ; TX : messages envoyés
const uint32_t TX_RESERVE_BLOCK = 100;
uint32_t txCounter = 0;
uint32_t txReserved = 0;
uint32_t rxCounter = 0;

void setup() {
    Serial.begin(9600);

    if (!verifyFirmwareSignature()) {
        Serial.println("SECURE BOOT: Verification failed!");
        while (true) {delay(1000);}
    }
    Serial.println("SECURE BOOT: Firmware verified!");
    pinMode(ledPin, OUTPUT);
    pinMode(buttonPin, INPUT_PULLDOWN);
    buildIdentity();
    WiFi.mode(WIFI_STA);          // Mode station
    WiFi.setAutoReconnect(true);  // Reconnexion automatique en cas de perte du Wi-Fi
    WiFi.begin(wifiSsid, wifiPassword);
    loadOrCreateKeys();
    loadCounters();
    mqtt.setServer(brokerIp, 1883);
    mqtt.setBufferSize(512);
    mqtt.setCallback(callback);
    Serial.println("Connexion au Wi-Fi...");
}
// ---------- Timing / button ----------
unsigned long lastMqttAttempt = 0;
unsigned long lastReading = 0;

int lastRawButtonState = LOW;
int stableButtonState = LOW;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 20;

bool b64Encode(const uint8_t *in, size_t inLen, char *out, size_t outSize) {
  if (outSize == 0) return false;
  size_t olen = 0;
  if (mbedtls_base64_encode((unsigned char *)out, outSize - 1, &olen, in, inLen) != 0) {
    return false;
  }
  out[olen] = '\0';
  return true;
}

bool b64Decode(const char *in, uint8_t *out, size_t outSize, size_t &outLen) {
  size_t olen = 0;
  if (mbedtls_base64_decode(out, outSize, &olen, (const unsigned char *)in, strlen(in)) != 0) {
    return false;
  }
  outLen = olen;
  return true;
}

bool constantTimeEqual(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= a[i] ^ b[i];
  return diff == 0;
}

bool computeHmac(const char *text, uint8_t *tag) {
  const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (info == NULL) return false;
  return mbedtls_md_hmac(info, HMAC_KEY, HMAC_KEY_SIZE, (const unsigned char *)text, strlen(text), tag) == 0;
}

// SECURE mode: device|direction|topic|counter|iv|ciphertext
bool buildSignedText(char *out, size_t outSize, const char *direction, const char *topic, uint32_t counter, const char *ivB64, const char *ctB64) {
  int n = snprintf(out, outSize, "%s|%s|%s|%lu|%s|%s", deviceId, direction, topic, (unsigned long)counter, ivB64, ctB64);
  return n > 0 && (size_t)n < outSize;
}

// HMAC mode: device|direction|topic|counter|plaintext
bool buildSignedPlain(char *out, size_t outSize, const char *direction, const char *topic, uint32_t counter, const char *plaintext) {
  int n = snprintf(out, outSize, "%s|%s|%s|%lu|%s", deviceId, direction, topic, (unsigned long)counter, plaintext);
  return n > 0 && (size_t)n < outSize;
}

#ifndef DEVICE_ID
#error "Define DEVICE_ID as esp32-a or esp32-b"
#endif

void buildIdentity() {
  snprintf(deviceId, sizeof(deviceId), "%s", DEVICE_ID);
  snprintf(tempTopic, sizeof(tempTopic), "esp32/%s/temperature", deviceId);
  snprintf(humTopic, sizeof(humTopic), "esp32/%s/humidity", deviceId);
  snprintf(buttonTopic, sizeof(buttonTopic), "esp32/%s/button", deviceId);
  snprintf(ledTopic, sizeof(ledTopic), "esp32/%s/led", deviceId);

  Serial.printf("Device ID: %s\n", deviceId);
  Serial.printf("Security mode: %s\n", SECURITY_MODE_NAME);
}

void printProvisioningInfo() {
  char aesB64[32];
  char hmacB64[64];
  b64Encode(AES_KEY, AES_KEY_SIZE, aesB64, sizeof(aesB64));
  b64Encode(HMAC_KEY, HMAC_KEY_SIZE, hmacB64, sizeof(hmacB64));
  Serial.printf("Server file name : %s_keys.json\n", deviceId);
  Serial.printf("{Content : \"aes_key_b64\": \"%s\", \"hmac_key_b64\": \"%s\"}\n", aesB64, hmacB64);
}


void loadOrCreateKeys() {
  size_t aesLen = 0;
  size_t hmacLen = 0;
  bool aesOk = b64Decode(PROVISION_AES_B64, AES_KEY, AES_KEY_SIZE, aesLen);
  bool hmacOk = b64Decode(PROVISION_HMAC_B64, HMAC_KEY, HMAC_KEY_SIZE, hmacLen);
  if (!aesOk || aesLen != AES_KEY_SIZE ||
      !hmacOk || hmacLen != HMAC_KEY_SIZE) {
    Serial.println("ERROR: invalid provisioning keys");
    while (true) delay(1000);
  }

  if (!prefs.begin("security", false)) {
    Serial.println("ERROR: could not open security NVS");
    while (true) delay(1000);
  }

  uint8_t storedAes[AES_KEY_SIZE];
  uint8_t storedHmac[HMAC_KEY_SIZE];
  bool aesMatches = prefs.getBytesLength("aes_key") == AES_KEY_SIZE && prefs.getBytes("aes_key", storedAes, sizeof(storedAes)) == AES_KEY_SIZE && constantTimeEqual(storedAes, AES_KEY, AES_KEY_SIZE);
  bool hmacMatches = prefs.getBytesLength("hmac_key") == HMAC_KEY_SIZE && prefs.getBytes("hmac_key", storedHmac, sizeof(storedHmac)) == HMAC_KEY_SIZE && constantTimeEqual(storedHmac, HMAC_KEY, HMAC_KEY_SIZE);

  bool aesStored = aesMatches || prefs.putBytes("aes_key", AES_KEY, AES_KEY_SIZE) == AES_KEY_SIZE;
  bool hmacStored = hmacMatches || prefs.putBytes("hmac_key", HMAC_KEY, HMAC_KEY_SIZE) == HMAC_KEY_SIZE;
  prefs.end();

  if (!aesStored || !hmacStored) {
    Serial.println("ERROR: could not save provisioning keys in NVS");
    while (true) delay(1000);
  }

  Serial.println(aesMatches && hmacMatches ? "Provisioned keys match NVS" : "Provisioned keys updated in NVS");
}


void loadCounters() {
  if (!USES_COUNTER) {
    Serial.println("Counters : not used in this mode");
    return;
  }

  prefs.begin("security", false);
  txCounter = prefs.getUInt("tx_reserved", 0);
  txReserved = txCounter + TX_RESERVE_BLOCK;
  prefs.putUInt("tx_reserved", txReserved);
  rxCounter = prefs.getUInt("rx_last", 0);
  prefs.end();
  Serial.printf("Counters : TX starts after %lu, RX last accepted %lu\n", (unsigned long)txCounter, (unsigned long)rxCounter);
}

uint32_t nextTxCounter() {
  txCounter++;
  if (txCounter >= txReserved) {
    txReserved = txCounter + TX_RESERVE_BLOCK;
    prefs.begin("security", false);
    prefs.putUInt("tx_reserved", txReserved);
    prefs.end();
  }
  return txCounter;
}

void saveRxCounter() {
  prefs.begin("security", false);
  prefs.putUInt("rx_last", rxCounter);
  prefs.end();
}

// ---------- Shared helpers for message parsing ----------
bool rejectMalformed() {
  Serial.println("REJECTED: malformed message");
  return false;
}

// Counter: ASCII digits only, fits in 32 bits
bool parseCounter(const char *text, uint32_t &counter) {
  size_t cl = strlen(text);
  if (cl == 0 || cl > 10) return false;
  uint64_t c = 0;
  for (size_t i = 0; i < cl; i++) {
    if (text[i] < '0' || text[i] > '9') return false;
    c = c * 10 + (text[i] - '0');
  }
  if (c > 0xFFFFFFFFULL) return false;
  counter = (uint32_t)c;
  return true;
}

bool isReplay(uint32_t counter) {
  if (counter <= rxCounter) {
    Serial.printf("REJECTED: replayed counter %lu (last accepted: %lu)\n",
                  (unsigned long)counter, (unsigned long)rxCounter);
    return true;
  }
  return false;
}

void acceptRxCounter(uint32_t counter) {
  rxCounter = counter;
  saveRxCounter();
}

bool copyPlaintext(const char *src, char *out, size_t outSize) {
  size_t n = strlen(src);
  if (n + 1 > outSize) return false;
  memcpy(out, src, n + 1);
  return true;
}

// NONE : plaintext
bool encodeNone(const char *topic, const char *plaintext, char *out, size_t outSize) {
  int n = snprintf(out, outSize, "%s", plaintext);
  return n > 0 && (size_t)n < outSize;
}

// COUNTER : counter|plaintext
bool encodeCounter(const char *topic, const char *plaintext, char *out, size_t outSize) {
  uint32_t counter = nextTxCounter();
  int n = snprintf(out, outSize, "%lu|%s", (unsigned long)counter, plaintext);
  return n > 0 && (size_t)n < outSize;
}

// HMAC : counter|plaintext|HMAC
bool encodeHmac(const char *topic, const char *plaintext, char *out, size_t outSize) {
  uint32_t counter = nextTxCounter();

  char signedText[SIGNED_BUF_SIZE];
  if (!buildSignedPlain(signedText, sizeof(signedText), DIR_TX, topic, counter, plaintext)) return false;

  uint8_t tag[TAG_SIZE];
  if (!computeHmac(signedText, tag)) return false;
  char tagB64[64];
  if (!b64Encode(tag, TAG_SIZE, tagB64, sizeof(tagB64))) return false;

  int n = snprintf(out, outSize, "%lu|%s|%s", (unsigned long)counter, plaintext, tagB64);
  return n > 0 && (size_t)n < outSize;
}

// SECURE : counter|IV|ciphertext|HMAC  (unchanged logic)
bool encodeSecure(const char *topic, const char *plaintext, char *out, size_t outSize) {
  size_t len = strlen(plaintext);

  size_t paddedLen = ((len / BLOCK_SIZE) + 1) * BLOCK_SIZE;
  uint8_t padded[MAX_CIPHERTEXT];
  memcpy(padded, plaintext, len);
  memset(padded + len, (uint8_t)(paddedLen - len), paddedLen - len);
  uint8_t iv[IV_SIZE];
  esp_fill_random(iv, IV_SIZE);

  uint8_t ivWork[IV_SIZE];
  memcpy(ivWork, iv, IV_SIZE);
  uint8_t ciphertext[MAX_CIPHERTEXT];

  mbedtls_aes_context aes;
  mbedtls_aes_init(&aes);
  mbedtls_aes_setkey_enc(&aes, AES_KEY, AES_KEY_SIZE * 8);
  int rc = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, paddedLen, ivWork, padded, ciphertext);
  mbedtls_aes_free(&aes);
  if (rc != 0) return false;

  char ivB64[32];
  char ctB64[96];
  if (!b64Encode(iv, IV_SIZE, ivB64, sizeof(ivB64))) return false;
  if (!b64Encode(ciphertext, paddedLen, ctB64, sizeof(ctB64))) return false;

  uint32_t counter = nextTxCounter();
  char signedText[SIGNED_BUF_SIZE];
  if (!buildSignedText(signedText, sizeof(signedText), DIR_TX, topic, counter, ivB64, ctB64)) {
    return false;
  }

  uint8_t tag[TAG_SIZE];
  if (!computeHmac(signedText, tag)) return false;
  char tagB64[64];
  if (!b64Encode(tag, TAG_SIZE, tagB64, sizeof(tagB64))) return false;

  int n = snprintf(out, outSize, "%lu|%s|%s|%s", (unsigned long)counter, ivB64, ctB64, tagB64);
  return n > 0 && (size_t)n < outSize;
}

// Dispatcher: picks the encoder for the compile-time mode
bool encodeMessage(const char *topic, const char *plaintext, char *out, size_t outSize) {
  if (strlen(plaintext) > MAX_PLAINTEXT) {
    Serial.println("Plaintext too long");
    return false;
  }

  switch (SECURITY_MODE) {
    case MODE_NONE:    return encodeNone(topic, plaintext, out, outSize);
    case MODE_COUNTER: return encodeCounter(topic, plaintext, out, outSize);
    case MODE_HMAC:    return encodeHmac(topic, plaintext, out, outSize);
    default:           return encodeSecure(topic, plaintext, out, outSize);
  }
}

bool publishMessage(const char *topic, const char *plaintext) {
  char message[MSG_BUF_SIZE];
  if (!encodeMessage(topic, plaintext, message, sizeof(message))) {
    Serial.println("Encoding failed");
    return false;
  }
  return mqtt.publish(topic, message);
}

// NONE : plaintext
bool decodeNone(const char *topic, char *msg, char *out, size_t outSize) {
  if (!copyPlaintext(msg, out, outSize)) return rejectMalformed();
  return true;
}

// COUNTER : counter|plaintext
bool decodeCounter(const char *topic, char *msg, char *out, size_t outSize) {
  char *plainText = strchr(msg, '|');
  if (!plainText) return rejectMalformed();
  *plainText++ = '\0';
  if (strchr(plainText, '|')) return rejectMalformed();

  uint32_t counter;
  if (!parseCounter(msg, counter)) return rejectMalformed();

  if (isReplay(counter)) return false;
  if (!copyPlaintext(plainText, out, outSize)) return rejectMalformed();

  acceptRxCounter(counter);
  return true;
}

// HMAC : counter|plaintext|HMAC
bool decodeHmac(const char *topic, char *msg, char *out, size_t outSize) {
  char *plainText = strchr(msg, '|');
  if (!plainText) return rejectMalformed();
  *plainText++ = '\0';
  char *tagB64 = strchr(plainText, '|');
  if (!tagB64) return rejectMalformed();
  *tagB64++ = '\0';
  if (strchr(tagB64, '|')) return rejectMalformed();

  uint32_t counter;
  if (!parseCounter(msg, counter)) return rejectMalformed();
  if (strlen(plainText) > MAX_PLAINTEXT) return rejectMalformed();

  uint8_t receivedTag[TAG_SIZE + 4];
  size_t tagLen = 0;
  if (!b64Decode(tagB64, receivedTag, sizeof(receivedTag), tagLen) || tagLen != TAG_SIZE) {
    return rejectMalformed();
  }

  char signedText[SIGNED_BUF_SIZE];
  if (!buildSignedPlain(signedText, sizeof(signedText), DIR_RX, topic, counter, plainText)) {
    return rejectMalformed();
  }

  uint8_t expectedTag[TAG_SIZE];
  if (!computeHmac(signedText, expectedTag) || !constantTimeEqual(receivedTag, expectedTag, TAG_SIZE)) {
    Serial.println("REJECTED: invalid HMAC");
    return false;
  }

  if (isReplay(counter)) return false;
  if (!copyPlaintext(plainText, out, outSize)) return rejectMalformed();

  acceptRxCounter(counter);
  return true;
}

// SECURE : counter|IV|ciphertext|HMAC  (original logic, HMAC checked before decryption)
bool decodeSecure(const char *topic, char *msg, char *out, size_t outSize) {
  char *counterText = msg;
  char *ivB64 = strchr(counterText, '|');
  if (!ivB64) goto malformed;
  *ivB64++ = '\0';
  {
    char *ctB64 = strchr(ivB64, '|');
    if (!ctB64) goto malformed;
    *ctB64++ = '\0';
    char *tagB64 = strchr(ctB64, '|');
    if (!tagB64) goto malformed;
    *tagB64++ = '\0';
    if (strchr(tagB64, '|')) goto malformed;

    // Counter: digits only, fits in 32 bits
    uint32_t counter;
    if (!parseCounter(counterText, counter)) goto malformed;

    // Base64 decode
    uint8_t iv[IV_SIZE + 4];
    uint8_t ciphertext[MAX_CIPHERTEXT + 4];
    uint8_t receivedTag[TAG_SIZE + 4];
    size_t ivLen = 0, ctLen = 0, tagLen = 0;

    if (!b64Decode(ivB64, iv, sizeof(iv), ivLen) || ivLen != IV_SIZE) goto malformed;
    if (!b64Decode(ctB64, ciphertext, sizeof(ciphertext), ctLen) ||
        ctLen == 0 || ctLen > MAX_CIPHERTEXT || ctLen % BLOCK_SIZE != 0) goto malformed;
    if (!b64Decode(tagB64, receivedTag, sizeof(receivedTag), tagLen) || tagLen != TAG_SIZE) goto malformed;

    // HMAC
    char signedText[SIGNED_BUF_SIZE];
    if (!buildSignedText(signedText, sizeof(signedText), DIR_RX, topic, counter, ivB64, ctB64)) goto malformed;

    uint8_t expectedTag[TAG_SIZE];
    if (!computeHmac(signedText, expectedTag) || !constantTimeEqual(receivedTag, expectedTag, TAG_SIZE)) {
      Serial.println("REJECTED: invalid HMAC");
      return false;
    }

    // Counter
    if (isReplay(counter)) return false;

    // Decryption
    uint8_t plain[MAX_CIPHERTEXT];
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_dec(&aes, AES_KEY, AES_KEY_SIZE * 8);
    int rc = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, ctLen, iv, ciphertext, plain);
    mbedtls_aes_free(&aes);
    if (rc != 0) goto malformed;

    // Padding
    uint8_t pad = plain[ctLen - 1];
    if (pad == 0 || pad > BLOCK_SIZE || pad > ctLen) goto malformed;
    for (size_t i = ctLen - pad; i < ctLen; i++) {
      if (plain[i] != pad) goto malformed;
    }
    size_t plainLen = ctLen - pad;
    if (plainLen + 1 > outSize) goto malformed;

    memcpy(out, plain, plainLen);
    out[plainLen] = '\0';

    acceptRxCounter(counter);
    return true;
  }
malformed:
  return rejectMalformed();
}

// Dispatcher: picks the decoder for the compile-time mode
bool decodeMessage(const char *topic, const byte *payload, unsigned int length, char *out, size_t outSize) {
  if (length == 0 || length >= MSG_BUF_SIZE) {
    Serial.println("REJECTED: bad message size");
    return false;
  }
  char msg[MSG_BUF_SIZE];
  memcpy(msg, payload, length);
  msg[length] = '\0';

  switch (SECURITY_MODE) {
    case MODE_NONE:    return decodeNone(topic, msg, out, outSize);
    case MODE_COUNTER: return decodeCounter(topic, msg, out, outSize);
    case MODE_HMAC:    return decodeHmac(topic, msg, out, outSize);
    default:           return decodeSecure(topic, msg, out, outSize);
  }
}

void callback(char *topic, byte *payload, unsigned int length) {
  if (strcmp(topic, ledTopic) != 0) return;

  char plain[MAX_PLAINTEXT + 1];
  if (!decodeMessage(topic, payload, length, plain, sizeof(plain))) return;
  if (plain[0] == '\0') return;

  digitalWrite(ledPin, plain[0] == '1' ? HIGH : LOW);
}



void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  const unsigned long now = millis();

  // Espacement des tentatives de connexion/reconnexion de cinq secondes
  if (!mqtt.connected()) {
    if (now - lastMqttAttempt >= 5000) {
      lastMqttAttempt = now;

      if (mqtt.connect(deviceId)) {
        Serial.println("Connecte au broker MQTT");
        mqtt.subscribe(ledTopic);  // Réabonnement après chaque connexion
      } else {
        Serial.print("Echec MQTT, code ");
        Serial.println(mqtt.state());
      }
    }
    return;
  }

  mqtt.loop();

  int rawButtonState = digitalRead(buttonPin);

  if (rawButtonState != lastRawButtonState) {
    lastDebounceTime = millis();
    lastRawButtonState = rawButtonState;
  }

  if (millis() - lastDebounceTime > debounceDelay && rawButtonState != stableButtonState) {
    stableButtonState = rawButtonState;

    // Event published on OUR OWN button topic; the server relays it to the peer's LED
    const char *message = (stableButtonState == HIGH) ? "1" : "0";
    if (!publishMessage(buttonTopic, message)) {
      Serial.println("Echec de publication du bouton");
    }
  }

  if (now - lastReading < 5000) {
    return;
  }
  lastReading = now;

  int temperature = 0;
  int humidity = 0;
  const int result = dht11.readTemperatureHumidity(temperature, humidity);

  if (result != 0) {
    Serial.println(DHT11::getErrorString(result));
    return;
  }

  Serial.printf("DHT11 : %d C, %d %%\n", temperature, humidity);

  char temperatureText[12];
  char humidityText[12];
  snprintf(temperatureText, sizeof(temperatureText), "%d", temperature);
  snprintf(humidityText, sizeof(humidityText), "%d", humidity);

  const bool temperatureSent = publishMessage(tempTopic, temperatureText);
  const bool humiditySent = publishMessage(humTopic, humidityText);

  if (!temperatureSent || !humiditySent) {
    Serial.println("Echec de publication MQTT");
  }
}
