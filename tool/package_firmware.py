#!/usr/bin/env python3
"""Combine the STM32F405 BootLoader and APP images for one-shot SWD flashing."""
from pathlib import Path
import struct
import sys
import zlib

BOOT_ADDR = 0x08000000
APP_ADDR = 0x08008000
BOOT_INFO_ADDR = 0x080C0000
BOOT_MAILBOX_ADDR = 0x2001FFF8
BOOT_INFO_MAGIC = 0x434C4931
BOOT_STATE_VALID = 0x56414C44


def validate_vector(image: bytes, address: int) -> None:
    if len(image) < 8:
        raise ValueError(f"Image at 0x{address:08X} is too small")

    stack, reset = struct.unpack_from("<II", image)
    valid_stack = 0x20000000 < stack <= BOOT_MAILBOX_ADDR and stack % 8 == 0
    valid_reset = (reset & 1) != 0 and address + 8 <= (reset & ~1) < address + len(image)
    if not valid_stack or not valid_reset:
        raise ValueError(f"Invalid vector table at 0x{address:08X}")


def main() -> int:
    if len(sys.argv) != 4:
        raise SystemExit("usage: package_firmware.py BOOTLOADER.bin APP.bin OUTPUT.bin")

    boot_path, app_path, output_path = map(Path, sys.argv[1:])
    boot = boot_path.read_bytes()
    app = app_path.read_bytes()

    if len(boot) > APP_ADDR - BOOT_ADDR:
        raise ValueError("BootLoader exceeds its 32 KiB flash partition")
    if len(app) > BOOT_INFO_ADDR - APP_ADDR:
        raise ValueError("APP exceeds its 736 KiB flash partition")
    validate_vector(boot, BOOT_ADDR)
    validate_vector(app, APP_ADDR)

    boot_info = struct.pack(
        "<8I",
        BOOT_INFO_MAGIC,
        BOOT_STATE_VALID,
        APP_ADDR,
        len(app),
        zlib.crc32(app),
        1,
        0xFFFFFFFF,
        0xFFFFFFFF,
    )
    valid_record_offset = BOOT_INFO_ADDR - BOOT_ADDR + len(boot_info)
    image = bytearray(b"\xFF" * (valid_record_offset + len(boot_info)))
    image[:len(boot)] = boot
    app_offset = APP_ADDR - BOOT_ADDR
    image[app_offset:app_offset + len(app)] = app
    image[valid_record_offset:valid_record_offset + len(boot_info)] = boot_info

    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(image)
    print(f"Combined firmware: {output_path}")
    print(f"BootLoader: {len(boot)} bytes at 0x{BOOT_ADDR:08X}")
    print(f"APP: {len(app)} bytes at 0x{APP_ADDR:08X}, CRC32=0x{zlib.crc32(app):08X}")
    print(f"BootInfo VALID record: 0x{BOOT_INFO_ADDR + len(boot_info):08X}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
