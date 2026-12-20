import argparse
import base64
import json
import os
import secrets
from pathlib import Path
from Crypto.Hash import SHA256
from Crypto.Protocol.KDF import HKDF

DEFAULT_MASTER_FILE = Path(__file__).with_name("master_key.json")
PROTOCOL_INFO = b"ELECH423/ESP32-MQTT/device-keys/v1"
FIRMWARE_INFO = b"ELECH423/ESP32-firmware-auth/v1"


def create_master_key(path: Path) -> None:
    """Create a fresh 32-byte random master key; refuse to overwrite."""
    if path.exists():
        raise FileExistsError(
            f"{path} already exists. Refusing to overwrite an existing master key."
        )

    path.parent.mkdir(parents=True, exist_ok=True)
    master = secrets.token_bytes(32)
    content = {
        "format": "ELECH423-master-key-v1",
        "master_key_b64": base64.b64encode(master).decode("ascii"),
    }

    # Exclusive creation avoids accidental replacement.
    with path.open("x", encoding="utf-8") as file:
        json.dump(content, file, indent=2)
        file.write("\n")

    try:
        os.chmod(path, 0o600)
    except OSError:
        pass

    print(f"Created master key: {path}")
    print("Keep this file server-side and out of version control.")


def load_master_key(path: Path = DEFAULT_MASTER_FILE) -> bytes:
    """Load and validate the server's 32-byte master key."""
    try:
        content = json.loads(path.read_text(encoding="utf-8"))
        if content.get("format") != "ELECH423-master-key-v1":
            raise ValueError("Unexpected master-key file format")
        master = base64.b64decode(content["master_key_b64"], validate=True)
    except FileNotFoundError as exc:
        raise RuntimeError(
            f"Master key not found at {path}. Run: "
            f"python3 {Path(__file__).name} --init-master-key"
        ) from exc
    except (KeyError, json.JSONDecodeError, ValueError) as exc:
        raise RuntimeError(f"Invalid master-key file: {path}") from exc

    if len(master) != 32:
        raise RuntimeError("Master key must be exactly 32 bytes (256 bits).")
    return master


def derive_device_keys(master_key: bytes, device_id: str) -> tuple[bytes, bytes]:
    """
    Return (AES-128 key, HMAC-SHA256 key) for one device.

    Device IDs must be unique and stable. The same derivation must be
    implemented identically on the ESP32 during manufacturing/provisioning.
    """
    if not device_id or len(device_id.encode("utf-8")) > 128:
        raise ValueError("device_id must be non-empty and at most 128 UTF-8 bytes")

    device_key_material = HKDF(
        master=master_key,
        key_len=48,
        salt=device_id.encode("utf-8"),
        hashmod=SHA256,
        context=PROTOCOL_INFO,
    )
    return device_key_material[:16], device_key_material[16:]

def derive_firmware_key(master_key: bytes) -> bytes:
    """
    Derive one project-wide HMAC-SHA256 key for firmware authentication.

    This key is separate from the per-device MQTT keys.
    Both ESP32s use the same firmware key because they run the same firmware.
    """
    return HKDF(
        master=master_key,
        key_len=32,
        salt=b"ELECH423",
        hashmod=SHA256,
        context=FIRMWARE_INFO,
    )

def write_device_provisioning_file(master_key: bytes, device_id: str, output_path: Path) -> None:
    """Write a manufacturing/provisioning file containing only this device's keys."""
    if output_path.exists():
        raise FileExistsError(f"{output_path} already exists. Refusing to overwrite device keys.")

    aes_key, hmac_key = derive_device_keys(master_key, device_id)
    content = {
        "format": "ELECH423-device-keys-v1",
        "device_id": device_id,
        "aes_key_b64": base64.b64encode(aes_key).decode("ascii"),
        "hmac_key_b64": base64.b64encode(hmac_key).decode("ascii"),
    }

    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("x", encoding="utf-8") as file:
        json.dump(content, file, indent=2)
        file.write("\n")

    try:
        os.chmod(output_path, 0o600)
    except OSError:
        pass

    print(f"Created device provisioning file: {output_path}")
    print("It contains only this device's derived keys, not the master key.")


def main() -> None:
    parser = argparse.ArgumentParser(description="ESP32 MQTT key management")
    parser.add_argument(
        "--master-file",
        type=Path,
        default=DEFAULT_MASTER_FILE,
        help=f"Master-key JSON file (default: {DEFAULT_MASTER_FILE})",
    )
    parser.add_argument(
        "--init-master-key",
        action="store_true",
        help="Create a new random 256-bit master key",
    )
    parser.add_argument(
        "--provision",
        metavar="DEVICE_ID",
        help="Derive and export keys for one ESP32 device",
    )
    parser.add_argument(
        "--out",
        type=Path,
        help="Output provisioning file (required with --provision)",
    )
    args = parser.parse_args()

    if args.init_master_key:
        create_master_key(args.master_file)
        return

    if args.provision:
        if not args.out:
            parser.error("--out is required with --provision")
        master = load_master_key(args.master_file)
        write_device_provisioning_file(master, args.provision, args.out)
        return

    parser.print_help()


if __name__ == "__main__":
    main()
