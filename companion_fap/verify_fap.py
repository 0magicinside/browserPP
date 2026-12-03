#!/usr/bin/env python3
"""Verify a built Flipper Zero .fap binary against its SDK's api_symbols.csv."""
import argparse
import csv
import hashlib
import json
import os
import struct
import subprocess
import sys


def verify_fap(fap_path: str, csv_path: str, readelf: str):
    sh_out = subprocess.check_output([readelf, "-S", fap_path], text=True)
    meta_off = meta_sz = None
    for line in sh_out.splitlines():
        if ".fapmeta" in line:
            parts = line.split()
            idx = parts.index(".fapmeta")
            meta_off = int(parts[idx + 3], 16)
            meta_sz = int(parts[idx + 4], 16)
            break
    if meta_off is None:
        raise RuntimeError(f"Missing .fapmeta section in {fap_path}")

    with open(fap_path, "rb") as f:
        data = f.read()
    meta = data[meta_off : meta_off + meta_sz]
    magic, mver, api_minor, api_major, hw, stack, app_ver, name_bytes = struct.unpack(
        "<IIHHhhI32s", meta[:52]
    )
    if magic != 0x52474448 or mver != 1:
        raise RuntimeError(f"Invalid .fapmeta header (magic=0x{magic:08x}, mver={mver}) in {fap_path}")
    if hw != 7:
        raise RuntimeError(f"Unexpected hw_target={hw} (expected 7) in {fap_path}")

    with open(csv_path, encoding="utf-8") as cf:
        rows = list(csv.reader(cf))
    csv_ver = next((r[2] for r in rows if r and r[0] == "Version"), "?")
    valid = {r[2] for r in rows if r and r[0] in ("Function", "Variable") and r[1] == "+"}

    syms_out = subprocess.check_output([readelf, "-sW", fap_path], text=True)
    und = [
        line.split()[7]
        for line in syms_out.splitlines()
        if len(line.split()) >= 8 and line.split()[6] == "UND"
    ]
    missing = [s for s in und if s not in valid]
    if missing:
        raise RuntimeError(f"Unresolved symbols in {fap_path} against {csv_path}: {missing}")

    return {
        "file": os.path.basename(fap_path),
        "name": name_bytes.split(b"\0", 1)[0].decode("ascii", "replace"),
        "appVersion": f"{app_ver >> 16}.{app_ver & 0xFFFF}",
        "apiMajor": api_major,
        "apiMinor": api_minor,
        "csvVersion": csv_ver,
        "hwTarget": hw,
        "stackSize": stack,
        "undCount": len(und),
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    }


def main():
    parser = argparse.ArgumentParser(description="Verify Flipper Zero .fap ELF metadata and SDK symbols")
    parser.add_argument("--fap", required=True, help="Path to built .fap file")
    parser.add_argument("--csv", required=True, help="Path to SDK targets/f7/api_symbols.csv")
    parser.add_argument("--readelf", default="arm-none-eabi-readelf", help="Path to arm-none-eabi-readelf")
    parser.add_argument("--json-out", default="", help="Optional path to write verification metadata JSON")
    args = parser.parse_args()

    info = verify_fap(args.fap, args.csv, args.readelf)
    if args.json_out:
        with open(args.json_out, "w", encoding="utf-8") as jf:
            json.dump(info, jf, indent=2)
            jf.write("\n")
    print(
        f"[VERIFIED] {info['file']} ({info['size']}B) "
        f"name='{info['name']}' API={info['apiMajor']}.{info['apiMinor']} "
        f"(csv={info['csvVersion']}) UND={info['undCount']} SHA256={info['sha256'][:16]}"
    )


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        sys.exit(1)
