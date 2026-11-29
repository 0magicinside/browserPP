#!/usr/bin/env python3
"""Build and verify pp_bridge.fap binaries for OFW, Flipper-ARF, Momentum, Unleashed, and Doctor FW."""
import argparse
import csv
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(ROOT)
DEFAULT_OUT_DIR = os.path.join(REPO_ROOT, "web", "dist")

READELF = "/home/antigravity/.ufbt/toolchain/x86_64-linux/bin/arm-none-eabi-readelf"
UFBT_BIN = "/home/antigravity/.local/bin/ufbt"
TOOLCHAIN_BASE = "/home/antigravity/.ufbt"

TARGETS = [
    {
        "id": "ofw_api88",
        "kind": "ufbt",
        "sdk_home": "/home/antigravity/.ufbt",
        "filename": "pp_bridge_ofw_api88.fap",
        "label": "Official FW 1.4+ / 1.5.x (API 88.2)",
        "firmware": "Official",
        "apiMajor": 88,
        "compatMajor": 88,
        "copy_root_default": True,
    },
    {
        "id": "unleashed_api88",
        "kind": "ufbt",
        "sdk_home": "/tmp/ufbt_sdks/unlshd-095",
        "filename": "pp_bridge_unleashed_api88.fap",
        "label": "Unleashed unlshd-090..095 / dev (API 88.26)",
        "firmware": "Unleashed",
        "apiMajor": 88,
        "compatMajor": 88,
    },
    {
        "id": "unleashed_api87",
        "kind": "ufbt",
        "sdk_home": "/tmp/ufbt_sdks/unlshd-086",
        "filename": "pp_bridge_unleashed_api87.fap",
        "label": "Unleashed unlshd-083..089 (API 87.6)",
        "firmware": "Unleashed",
        "apiMajor": 87,
        "compatMajor": 87,
    },
    {
        "id": "momentum_api87",
        "kind": "ufbt",
        "sdk_home": "/tmp/ufbt_sdks/mntm-012",
        "filename": "pp_bridge_momentum_api87.fap",
        "label": "Momentum mntm-012 / dev (API 87.1)",
        "firmware": "Momentum",
        "apiMajor": 87,
        "compatMajor": 87,
    },
    {
        "id": "momentum_api86",
        "kind": "ufbt",
        "sdk_home": "/tmp/ufbt_sdks/mntm-011",
        "filename": "pp_bridge_momentum_api86.fap",
        "label": "Momentum mntm-010 / mntm-011 (API 86.0)",
        "firmware": "Momentum",
        "apiMajor": 86,
        "compatMajor": 86,
    },
    {
        "id": "arf_api90",
        "kind": "fbt",
        "repo_dir": "/tmp/fw_arf_90",
        "filename": "pp_bridge_arf_api90.fap",
        "label": "Flipper-ARF main / dev-e4610aae+ (API 90.2)",
        "firmware": "Flipper-ARF",
        "apiMajor": 90,
        "compatMajor": 90,
    },
    {
        "id": "arf_api89",
        "kind": "fbt",
        "repo_dir": "/tmp/fw_arf_89",
        "filename": "pp_bridge_arf_api89.fap",
        "label": "Flipper-ARF dev-ff919660..dev-6958d6ab (API 89.5)",
        "firmware": "Flipper-ARF",
        "apiMajor": 89,
        "compatMajor": 89,
    },
    {
        "id": "doctor_005_api90",
        "kind": "ufbt",
        "sdk_home": "/tmp/ufbt_sdks/doctor-005",
        "filename": "pp_bridge_doctor_005_api90.fap",
        "label": "Doctor FW doctor-005 / dev (API 90.10, new Keystore ABI)",
        "firmware": "The_Doctors_Firmware",
        "apiMajor": 90,
        "compatMajor": 87,
    },
    {
        "id": "doctor_004_api90",
        "kind": "ufbt",
        "sdk_home": "/tmp/ufbt_sdks/doctor-004",
        "filename": "pp_bridge_doctor_004_api90.fap",
        "label": "Doctor FW doctor-001..004 (API 90.7)",
        "firmware": "The_Doctors_Firmware",
        "apiMajor": 90,
        "compatMajor": 87,
    },
]


def verify_fap(fap_path: str, csv_path: str, expected_major: int):
    sh_out = subprocess.check_output([READELF, "-S", fap_path], text=True)
    meta_off = meta_sz = None
    for line in sh_out.splitlines():
        if ".fapmeta" in line:
            parts = line.split()
            idx = parts.index(".fapmeta")
            meta_off = int(parts[idx + 3], 16)
            meta_sz = int(parts[idx + 4], 16)
            break
    if meta_off is None:
        raise RuntimeError(f"Missing .fapmeta in {fap_path}")

    with open(fap_path, "rb") as f:
        data = f.read()
    meta = data[meta_off : meta_off + meta_sz]
    magic, mver, api_minor, api_major, hw, stack, app_ver, name_bytes = struct.unpack(
        "<IIHHhhI32s", meta[:52]
    )
    if magic != 0x52474448 or mver != 1:
        raise RuntimeError(f"Invalid .fapmeta header in {fap_path}")
    if hw != 7:
        raise RuntimeError(f"Unexpected hw_target={hw} in {fap_path}")
    if api_major != expected_major:
        raise RuntimeError(f"Expected API major {expected_major}, got {api_major} in {fap_path}")

    with open(csv_path, encoding="utf-8") as cf:
        rows = list(csv.reader(cf))
    csv_ver = next((r[2] for r in rows if r and r[0] == "Version"), "?")
    valid = {r[2] for r in rows if r and r[0] in ("Function", "Variable") and r[1] == "+"}

    syms_out = subprocess.check_output([READELF, "-sW", fap_path], text=True)
    und = [
        l.split()[7]
        for l in syms_out.splitlines()
        if len(l.split()) >= 8 and l.split()[6] == "UND"
    ]
    missing = [s for s in und if s not in valid]
    if missing:
        raise RuntimeError(f"Unresolved symbols in {fap_path}: {missing}")

    return {
        "apiMajor": api_major,
        "apiMinor": api_minor,
        "csvVersion": csv_ver,
        "hwTarget": hw,
        "stackSize": stack,
        "appVersion": f"{app_ver >> 16}.{app_ver & 0xFFFF}",
        "name": name_bytes.split(b"\0", 1)[0].decode("ascii", "replace"),
        "undCount": len(und),
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    }


def build_all(out_dir: str):
    faps_dir = os.path.join(out_dir, "faps")
    os.makedirs(faps_dir, exist_ok=True)
    manifest_variants = []

    for tgt in TARGETS:
        out_path = os.path.join(faps_dir, tgt["filename"])
        if tgt["kind"] == "ufbt":
            sdk_home = tgt["sdk_home"]
            if not os.path.isdir(os.path.join(sdk_home, "current")):
                raise RuntimeError(f"Missing uFBT SDK in {sdk_home}")
            work = f"/tmp/pp_build_{tgt['id']}"
            shutil.rmtree(work, ignore_errors=True)
            shutil.copytree(ROOT, work, ignore=shutil.ignore_patterns("__pycache__", "dist", ".vscode"))
            env = dict(os.environ, UFBT_HOME=sdk_home, FBT_TOOLCHAIN_PATH=TOOLCHAIN_BASE)
            subprocess.check_call([UFBT_BIN], cwd=work, env=env)
            shutil.copy2(os.path.join(work, "dist", "pp_bridge.fap"), out_path)
            csv_path = os.path.join(
                sdk_home, "current", "sdk_headers", "f7_sdk", "targets", "f7", "api_symbols.csv"
            )
        elif tgt["kind"] == "fbt":
            repo_dir = tgt["repo_dir"]
            if not os.path.isdir(repo_dir):
                raise RuntimeError(f"Missing firmware repo checkout in {repo_dir}")
            app_dir = os.path.join(repo_dir, "applications_user", "pp_bridge")
            shutil.rmtree(app_dir, ignore_errors=True)
            shutil.copytree(ROOT, app_dir, ignore=shutil.ignore_patterns("__pycache__", "dist", ".vscode"))
            env = dict(os.environ, FBT_NO_SYNC="1", FBT_TOOLCHAIN_PATH=TOOLCHAIN_BASE)
            subprocess.check_call(
                ["./fbt", "COMPACT=1", "DEBUG=0", "fap_pp_bridge"], cwd=repo_dir, env=env
            )
            shutil.copy2(
                os.path.join(repo_dir, "build", "f7-firmware-C", ".extapps", "pp_bridge.fap"),
                out_path,
            )
            csv_path = os.path.join(repo_dir, "targets", "f7", "api_symbols.csv")
        else:
            raise ValueError(tgt["kind"])

        info = verify_fap(out_path, csv_path, tgt["apiMajor"])
        if tgt.get("copy_root_default"):
            shutil.copy2(out_path, os.path.join(out_dir, "pp_bridge.fap"))

        entry = {
            "id": tgt["id"],
            "label": tgt["label"],
            "file": f"./faps/{tgt['filename']}",
            "firmware": tgt["firmware"],
            "compatMajor": tgt["compatMajor"],
            **info,
        }
        manifest_variants.append(entry)
        print(
            f"[OK] {tgt['id']:18s} {info['size']:6d}B  API={info['apiMajor']}.{info['apiMinor']}  UND={info['undCount']}  SHA256={info['sha256'][:12]}"
        )

    manifest_path = os.path.join(faps_dir, "manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as mf:
        json.dump({"bridgeVersion": 2, "variants": manifest_variants}, mf, indent=2)
        mf.write("\n")
    print(f"Wrote manifest: {manifest_path}")


def main():
    parser = argparse.ArgumentParser(description="Build all firmware-specific pp_bridge.fap variants")
    parser.add_argument("--out-dir", default=DEFAULT_OUT_DIR)
    args = parser.parse_args()
    build_all(args.out_dir)


if __name__ == "__main__":
    main()
