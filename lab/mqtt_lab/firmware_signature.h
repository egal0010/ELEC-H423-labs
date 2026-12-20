#pragma once
#include <stdint.h>

#define FW_ENFORCE 1
#define FW_DEBUG_PRINT_TAG 0
#define FW_SIG_MAGIC "FWAU"
#define FW_MIN_VERSION 1
#define FW_MAX_IMAGE_SIZE 0x140000  // upper bound for the app image (default 4 MB layout)
#define FW_TAG_SIZE 32

struct __attribute__((packed)) FwSigBlob {
  char magic[4];
  uint32_t version;
  uint32_t imageLen;
  uint8_t tag[FW_TAG_SIZE];
};
#define FW_SIG_META_LEN 12   // magic + version + imageLen

static const uint8_t FW_HMAC_KEY[32] = {
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
