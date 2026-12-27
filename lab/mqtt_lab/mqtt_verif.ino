#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <mbedtls/md.h>
#include <string.h>
#include <stddef.h>

// Software-level "secure boot": authenticates the running application image
// against a detached HMAC (fw.sig) before setup() continues.
// Steps: key provisioned? -> locate app + signature partitions -> read fw.sig ->
//        sanity-check metadata -> HMAC(key, metadata || image) -> constant-time compare.
// fw.sig lives in the unused SPIFFS partition so it stays OUTSIDE the authenticated bytes.
// Not hardware-enforced: this code and its key are part of the image they verify.

static bool fwEqual(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= a[i] ^ b[i];
  return diff == 0;
}

static bool fwKeyIsSet() {
  uint8_t acc = 0;
  for (size_t i = 0; i < sizeof(FW_HMAC_KEY); i++) acc |= FW_HMAC_KEY[i];
  return acc != 0;
}

static bool fwComputeTag(const esp_partition_t *app, const FwSigBlob &blob, uint8_t tag[FW_TAG_SIZE]) {
  const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (info == NULL) return false;

  mbedtls_md_context_t md;
  mbedtls_md_init(&md);
  bool ok = mbedtls_md_setup(&md, info, 1) == 0 && mbedtls_md_hmac_starts(&md, FW_HMAC_KEY, sizeof(FW_HMAC_KEY)) == 0 && mbedtls_md_hmac_update(&md, (const unsigned char *)&blob, FW_SIG_META_LEN) == 0;
  uint8_t buf[1024];
  for (size_t off = 0; ok && off < blob.imageLen; off += sizeof(buf)) {
    size_t n = blob.imageLen - off;
    if (n > sizeof(buf)) n = sizeof(buf);
    ok = esp_partition_read(app, off, buf, n) == ESP_OK && mbedtls_md_hmac_update(&md, buf, n) == 0;
    yield();
  }
  ok = ok && mbedtls_md_hmac_finish(&md, tag) == 0;
  mbedtls_md_free(&md);
  return ok;
}

static bool fwCheck() {
  if (!fwKeyIsSet()) {
    Serial.println("  ERROR: firmware key not provisioned in firmware_signature.h");
    return false;
  }

  const esp_partition_t *app = esp_ota_get_running_partition();
  const esp_partition_t *sigPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, NULL);
  if (app == NULL || sigPart == NULL) {
    Serial.println("  ERROR: app or signature partition not found");
    return false;
  }
  Serial.printf("  running app at 0x%06x, signature partition at 0x%06x\n",(unsigned)app->address, (unsigned)sigPart->address);
  FwSigBlob blob;
  if (esp_partition_read(sigPart, 0, &blob, sizeof(blob)) != ESP_OK) {
    Serial.println("  ERROR: cannot read signature partition");
    return false;
  }
  if (memcmp(blob.magic, FW_SIG_MAGIC, 4) != 0) {
    Serial.println("  ERROR: no signature file found (bad magic)");
    return false;
  }
  if (blob.version < FW_MIN_VERSION) {
    Serial.printf("  ERROR: version %lu is below the minimum %d\n", (unsigned long)blob.version, FW_MIN_VERSION);
    return false;
  }
  if (blob.imageLen == 0 || blob.imageLen > app->size || blob.imageLen > FW_MAX_IMAGE_SIZE) {
    Serial.printf("  ERROR: invalid image length %lu\n", (unsigned long)blob.imageLen);
    return false;
  }

  uint8_t computed[FW_TAG_SIZE];
  if (!fwComputeTag(app, blob, computed)) {
    Serial.println("  ERROR: HMAC computation failed");
    return false;
  }
  Serial.printf("  image: %lu bytes, version %lu\n", (unsigned long)blob.imageLen, (unsigned long)blob.version);
  bool ok = fwEqual(computed, blob.tag, FW_TAG_SIZE);
  if (!ok) {
    Serial.println("  tag MISMATCH: image or fw.sig was modified");
#if FW_DEBUG_PRINT_TAG
    Serial.print("  computed tag: ");
    for (size_t i = 0; i < FW_TAG_SIZE; i++) Serial.printf("%02x", computed[i]);
    Serial.println();
#endif
  }
  return ok;
}

bool verifyFirmwareSignature() {
  Serial.println("SECURE BOOT: verifying application image...");
  unsigned long start = millis();
  bool ok = fwCheck();
  Serial.printf("  verification took %lu ms\n", millis() - start);

#if !FW_ENFORCE
  if (!ok) {
    Serial.println("SECURE BOOT: WARNING - verification failed, continuing (FW_ENFORCE=0)");
    return true;
  }
#endif
  return ok;
}
