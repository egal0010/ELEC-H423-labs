import argparse
import hashlib
import hmac
import struct
from pathlib import Path

from key_manager import load_master_key, derive_firmware_key


def main():
    parser = argparse.ArgumentParser(
        description="ESP32 firmware HMAC authentication"
    )

    parser.add_argument(
        "image",
        nargs="?",
        type=Path,
        help="Compiled application binary (not the merged firmware binary)",
    )
    parser.add_argument(
        "output",
        nargs="?",
        type=Path,
        help="Detached authentication file to create (fw.sig)",
    )
    parser.add_argument(
        "--master-file",
        type=Path,
        help="Master-key JSON file (defaults to key_manager.py's default)",
    )
    parser.add_argument(
        "--version",
        type=int,
        default=1,
        help="Firmware version stored in the authenticated metadata",
    )
    parser.add_argument(
        "--emit-header",
        action="store_true",
        help="Print the C declaration for FW_HMAC_KEY and exit",
    )

    args = parser.parse_args()

    if not args.emit_header and (args.image is None or args.output is None):
        parser.error("image and output are required unless --emit-header is used")

    if not 0 <= args.version <= 0xFFFFFFFF:
        parser.error("--version must fit in an unsigned 32-bit integer")

    master_key = (
        load_master_key(args.master_file)
        if args.master_file
        else load_master_key()
    )
    firmware_key = derive_firmware_key(master_key)

    if args.emit_header:
        rows = [
            ", ".join(f"0x{byte:02x}" for byte in firmware_key[i:i + 16])
            for i in range(0, 32, 16)
        ]

        print(
            "static const uint8_t FW_HMAC_KEY[32] = {\n  "
            + ",\n  ".join(rows)
            + "\n};"
        )
        return

    image = args.image.read_bytes()

    # Must match the ESP32's packed FwSigBlob metadata:
    # magic (4 bytes) + version (u32 LE) + image length (u32 LE).
    metadata = struct.pack("<4sII", b"FWAU", args.version, len(image))

    tag = hmac.new(
        firmware_key,
        metadata + image,
        hashlib.sha256,
    ).digest()

    args.output.write_bytes(metadata + tag)

    print(f"Image:   {len(image)} bytes")
    print(f"Version: {args.version}")
    print(f"Tag:     {tag.hex()}")
    print(f"Created: {args.output} ({len(metadata) + len(tag)} bytes)")


if __name__ == "__main__":
    main()
