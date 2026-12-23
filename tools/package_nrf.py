"""Validate an application-only XIAO nRF52840 repeater UF2 for local/CI builds."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct

FAMILY = 0xADA52840
START = 0x27000
END = 0xED000
TARGET = "Xiao_nrf52_repeater"


def validate_uf2(path):
    data = path.read_bytes()
    if not data or len(data) % 512:
        raise ValueError("Invalid UF2 size")
    ranges = []
    seen = set()
    count = len(data)//512
    image = bytearray(b"\xff"*(END-START))
    for offset in range(0, len(data), 512):
        block = data[offset:offset+512]
        magic0, magic1, flags, address, length, index, total, family = struct.unpack_from("<8I", block)
        if (magic0 != 0x0A324655 or magic1 != 0x9E5D5157 or
                struct.unpack_from("<I", block, 508)[0] != 0x0AB16F30 or flags != 0x2000 or
                family != FAMILY or total != count or index >= count or index in seen or
                not 0 < length <= 476 or address % 4 or address < START or address+length > END):
            raise ValueError("UF2 block outside the XIAO application layout or incorrect family")
        seen.add(index)
        ranges.append((address, address+length))
        image[address-START:address-START+length] = block[32:32+length]
    ranges.sort()
    if ranges[0][0] != START or any(a[1] > b[0] for a, b in zip(ranges, ranges[1:])):
        raise ValueError("Missing application start or overlapping UF2 blocks")
    return bytes(image), ranges[-1][1]


def package(source, output, sha, version):
    image, end = validate_uf2(source)
    if version.encode() not in image:
        raise ValueError("Expected firmware identity missing from UF2")
    output.mkdir(parents=True, exist_ok=True)
    name = f"{TARGET}-{version}.uf2"
    dest = output / name
    shutil.copy2(source, dest)
    info = dict(target=TARGET, chip="nRF52840", commit=sha, version=version,
                start=START, end=end, family=f"{FAMILY:08x}", file=name,
                sha256=hashlib.sha256(dest.read_bytes()).hexdigest())
    (output / "nrf-build.json").write_text(json.dumps(info, indent=2)+"\n", encoding="utf-8")
    (output / "SHA256SUMS.txt").write_text(f"{info['sha256']}  {name}\n", encoding="utf-8")
    (output / "README.md").write_text(
        "# XIAO nRF52840 repeater development firmware\n\n"
        "This application-only UF2 targets the XIAO nRF52840 + supported SX1262 kit "
        "with the compatible Adafruit S140 v7 bootloader and existing repeater layout. "
        "It does not contain a SoftDevice, bootloader or filesystem image. "
        "Physical upgrade, settings preservation and recovery remain to be verified. "
        "Use a backed-up accessible test device and its UF2 bootloader. "
        "Do not select this on the ESP32-S3 USB flasher.\n", encoding="utf-8")
    return info


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--sha", required=True)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    print(json.dumps(package(args.source, args.output, args.sha, args.version), indent=2))
