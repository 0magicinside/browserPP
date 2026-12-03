#!/usr/bin/env python3
import concurrent.futures
import glob
import os
import subprocess
import sys

WEB_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.abspath(os.path.join(WEB_DIR, ".."))
SHIM_DIR = os.path.join(WEB_DIR, "flipper_shim")
DIST_DIR = os.path.join(WEB_DIR, "dist")
OBJ_MAIN_DIR = "/tmp/pp_wasm_obj_main"
OBJ_BF_DIR = "/tmp/pp_wasm_obj_bf"

os.makedirs(DIST_DIR, exist_ok=True)
os.makedirs(OBJ_MAIN_DIR, exist_ok=True)
os.makedirs(OBJ_BF_DIR, exist_ok=True)

COMMON_CFLAGS = [
    "--target=wasm32",
    "-mcpu=mvp",
    "-O2",
    "-std=gnu11",
    "-nostdlib",
    "-nostdinc",
    "-ffunction-sections",
    "-fdata-sections",
    "-isystem", os.path.join(SHIM_DIR, "libc"),
    "-I", SHIM_DIR,
    "-I", os.path.join(WEB_DIR, "gen_icons"),
    "-I", ROOT_DIR,
    '-DFAP_VERSION="4.1"',
    '-DAPP_ID="proto_pirate"',
    "-DPP_BROWSER_PORT=1",
    "-Wall",
    "-Wextra",
    "-Wno-unused-parameter",
    "-Wno-unused-function",
    "-Wno-unused-variable",
    "-Wno-sign-compare",
    "-Wno-format-security",
    "-Wno-format",
]

MAIN_DEFINES = [
    "-DPROTOPIRATE_CONFIG_PLUGIN_BUILD=1",
    "-DPROTOPIRATE_SAVED_INFO_PLUGIN_BUILD=1",
    "-DPROTOPIRATE_ABOUT_PLUGIN_BUILD=1",
    "-DPROTOPIRATE_EMULATE_PLUGIN_BUILD=1",
    "-DPROTOPIRATE_SUB_DECODE_PLUGIN_BUILD=1",
    "-DPROTOPIRATE_BRUTEFORCE_PLUGIN_BUILD=1",
    "-DPROTOPIRATE_REMOTE_ANALYZER_PLUGIN_BUILD=1",
]


def sorted_rel(paths):
    return sorted(paths, key=lambda p: os.path.relpath(p, ROOT_DIR).replace("\\", "/"))


def gather_main_sources():
    srcs = []
    # Root app files
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "protopirate_*.c"))))
    # Helpers (including RemoteAnalyzer)
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "helpers", "*.c"))))
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "helpers", "RemoteAnalyzer", "*.c"))))
    # Views
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "views", "*.c"))))
    # Scenes + Scene Plugins
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "scenes", "*.c"))))
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "scenes", "plugins", "*.c"))))
    # Protocols (all compiled once with both decoder + encoder) + 5 RX registries
    srcs.extend(sorted_rel(glob.glob(os.path.join(ROOT_DIR, "protocols", "*.c"))))
    for rx_plug in [
        "protopirate_am_plugin.c",
        "protopirate_am_vag_plugin.c",
        "protopirate_fm_plugin.c",
        "protopirate_fm_f4_plugin.c",
        "protopirate_fm_honda1_plugin.c",
    ]:
        srcs.append(os.path.join(ROOT_DIR, "protocols", "plugins", rx_plug))
    # Generated icons, assets, and shim
    srcs.append(os.path.join(WEB_DIR, "gen_icons", "icons_data.c"))
    srcs.append(os.path.join(WEB_DIR, "gen_assets", "embedded_assets.c"))
    srcs.extend(sorted_rel(glob.glob(os.path.join(SHIM_DIR, "**", "*.c"), recursive=True)))
    srcs.append(os.path.join(WEB_DIR, "browser_main.c"))
    return srcs


def gather_bf_sources():
    return [
        os.path.join(SHIM_DIR, "libc", "libc.c"),
        os.path.join(SHIM_DIR, "furi.c"),
        os.path.join(SHIM_DIR, "storage", "storage.c"),
        os.path.join(SHIM_DIR, "flipper_format", "flipper_format.c"),
        os.path.join(SHIM_DIR, "lib", "subghz", "subghz_blocks.c"),
        os.path.join(SHIM_DIR, "lib", "subghz", "subghz_core.c"),
        os.path.join(WEB_DIR, "gen_assets", "embedded_assets.c"),
        os.path.join(ROOT_DIR, "protocols", "protocols_common.c"),
        os.path.join(ROOT_DIR, "protocols", "keys.c"),
        os.path.join(ROOT_DIR, "protocols", "psa_crypto.c"),
        os.path.join(ROOT_DIR, "protocols", "psa_crypto_bf.c"),
        os.path.join(ROOT_DIR, "protocols", "renault_v1.c"),
        os.path.join(ROOT_DIR, "protocols", "bruteforce_core.c"),
        os.path.join(WEB_DIR, "bf_main.c"),
    ]


def compile_one(args):
    src, obj, extra_flags = args
    cmd = ["clang"] + COMMON_CFLAGS + extra_flags + ["-c", src, "-o", obj]
    res = subprocess.run(cmd, capture_output=True, text=True)
    return src, obj, res.returncode, res.stdout, res.stderr


def build_target(name, sources, obj_dir, extra_flags, out_wasm):
    clean = "--clean" in sys.argv
    jobs = []
    objs = []
    for src in sources:
        rel = os.path.relpath(src, ROOT_DIR).replace("/", "__").replace("\\", "__")
        obj = os.path.join(obj_dir, rel + ".o")
        objs.append(obj)
        if clean or not os.path.exists(obj) or os.path.getmtime(src) > os.path.getmtime(obj):
            jobs.append((src, obj, extra_flags))

    print(f"[{name}] Compiling {len(jobs)}/{len(sources)} units...")
    failed = False
    if jobs:
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for src, obj, rc, out, err in ex.map(compile_one, jobs):
                if err.strip():
                    sys.stderr.write(f"--- {os.path.relpath(src, ROOT_DIR)} ---\n{err}")
                if rc != 0:
                    failed = True
    if failed:
        raise SystemExit(1)

    print(f"[{name}] Linking {len(objs)} objects -> {os.path.relpath(out_wasm, ROOT_DIR)}")
    link_cmd = [
        "wasm-ld",
        "--no-entry",
        "--gc-sections",
        "--export-dynamic",
        "-z", "stack-size=262144",
        "--initial-memory=16777216",
        "-o", out_wasm,
    ] + objs
    res = subprocess.run(link_cmd, capture_output=True, text=True)
    if res.stderr.strip():
        sys.stderr.write(res.stderr)
    if res.returncode != 0:
        raise SystemExit(res.returncode)
    sz = os.path.getsize(out_wasm)
    print(f"[{name}] Built {os.path.relpath(out_wasm, ROOT_DIR)} ({sz:,} bytes)")


def find_wasm2js():
    import shutil
    candidates = [
        shutil.which("wasm2js"),
        os.path.expanduser("~/.local/bin/wasm2js"),
        os.path.expanduser("~/.local/share/pp_binaryen/node_modules/binaryen/bin/wasm2js"),
    ]
    for c in candidates:
        if c and os.path.exists(c):
            return c
    return None


def emit_wasm2js(wasm_path, out_js_path):
    wasm2js_bin = find_wasm2js()
    if not wasm2js_bin:
        print(f"[wasm2js] Skipped {os.path.basename(out_js_path)} (wasm2js not found)")
        return False
    res = subprocess.run([wasm2js_bin, "-O2", wasm_path, "-o", out_js_path], capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(res.stderr)
        raise SystemExit(res.returncode)
    sz = os.path.getsize(out_js_path)
    print(f"[wasm2js] Built {os.path.relpath(out_js_path, ROOT_DIR)} ({sz:,} bytes)")
    return True


def main():
    subprocess.run([sys.executable, os.path.join(WEB_DIR, "gen_assets.py")], check=True)
    main_wasm = os.path.join(DIST_DIR, "protopirate.wasm")
    bf_wasm = os.path.join(DIST_DIR, "bf_worker.wasm")
    build_target(
        "protopirate.wasm",
        gather_main_sources(),
        OBJ_MAIN_DIR,
        MAIN_DEFINES,
        main_wasm,
    )
    build_target(
        "bf_worker.wasm",
        gather_bf_sources(),
        OBJ_BF_DIR,
        [],
        bf_wasm,
    )
    emit_wasm2js(main_wasm, os.path.join(DIST_DIR, "protopirate_js.mjs"))
    emit_wasm2js(bf_wasm, os.path.join(DIST_DIR, "bf_worker_js.mjs"))


if __name__ == "__main__":
    main()
