#!/usr/bin/env python3
"""One-command ARM64 static-PIE build, ELF audit & Magisk ZIP packager for garnet_patcher."""
import argparse
import glob
import hashlib
import os
import platform
import re
import subprocess
import sys

DEFAULT_NDK = r"D:\dev\android-sdk\ndk\28.2.13676358"


def find_ndk_bin(ndk_arg):
    candidates = [
        ndk_arg,
        os.environ.get("ANDROID_NDK_HOME"),
        os.environ.get("ANDROID_NDK_ROOT"),
        DEFAULT_NDK,
    ]
    sys_name = platform.system().lower()
    host_tag = "windows-x86_64" if sys_name == "windows" else f"{sys_name}-x86_64"
    for root in candidates:
        if not root:
            continue
        bdir = os.path.join(root, "toolchains", "llvm", "prebuilt", host_tag, "bin")
        if os.path.isdir(bdir):
            return bdir
    raise SystemExit("ERR: Android NDK LLVM bin directory not found (pass --ndk or set ANDROID_NDK_HOME)")


def read_module_version(prop_path):
    with open(prop_path, "r", encoding="utf-8") as f:
        for line in f:
            if line.startswith("version="):
                return line.split("=", 1)[1].strip()
    return "v2.5.0"


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_elf(readelf, bin_path, require_zero_relocs=True):
    if require_zero_relocs:
        r_out = subprocess.check_output([readelf, "-r", bin_path], text=True)
        if "There are no relocations in this file." not in r_out:
            raise SystemExit(f"ERR: non-zero relocations in {bin_path}:\n{r_out}")

    hl_out = subprocess.check_output([readelf, "-h", "-l", bin_path], text=True)
    if "Type:" not in hl_out or "DYN" not in hl_out or "AArch64" not in hl_out:
        raise SystemExit(f"ERR: unexpected ELF header in {bin_path}")
    loads = re.findall(
        r"^\s*LOAD\s+\S+\s+\S+\s+\S+\s+\S+\s+\S+\s+([RWE ]+?)\s+(0x[0-9a-fA-F]+)\s*$",
        hl_out,
        re.M,
    )
    if not loads:
        raise SystemExit(f"ERR: no PT_LOAD segments found in {bin_path}")
    for flg, align_hex in loads:
        align = int(align_hex, 16)
        if align < 0x4000:
            raise SystemExit(f"ERR: PT_LOAD alignment {align_hex} < 0x4000 (not 16KB-page safe)")
        if "W" in flg and "E" in flg:
            raise SystemExit(f"ERR: RWX PT_LOAD segment found ({flg})")


def main():
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description="Build garnet_patcher ARM64 static-PIE & Magisk ZIP")
    ap.add_argument("--ndk", default=None, help="Path to Android NDK root")
    ap.add_argument("--out", default=None, help="Output ZIP path (default: dist/garnet-cam-tweaks-<version>.zip)")
    ap.add_argument("--no-zip", action="store_true", help="Compile & verify binary only")
    args = ap.parse_args()

    ndk_bin = find_ndk_bin(args.ndk)
    ext = ".exe" if os.name == "nt" else ""
    clang = os.path.join(ndk_bin, f"clang{ext}")
    readelf = os.path.join(ndk_bin, f"llvm-readelf{ext}")

    srcs = sorted(glob.glob(os.path.join(repo, "scripts", "src", "*.c")))
    if not srcs:
        raise SystemExit("ERR: no C sources found under scripts/src/")
    bin_out = os.path.join(repo, "module", "bin", "arm64", "garnet_patcher")
    os.makedirs(os.path.dirname(bin_out), exist_ok=True)

    cmd = [
        clang,
        "--target=aarch64-linux-gnu",
        "-fuse-ld=lld",
        "-Oz", "-flto",
        "-Wall", "-Wextra", "-Werror",
        "-nostdlib", "-ffreestanding", "-fno-builtin",
        "-static-pie", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
        "-fPIE", "-fvisibility=hidden", "-fdirect-access-external-data",
        "-fno-ident", "-ffunction-sections", "-fdata-sections",
        "-Wl,-e,_start", "-Wl,--gc-sections", "-Wl,--icf=all",
        "-Wl,-z,max-page-size=16384", "-Wl,--build-id=none", "-Wl,--strip-all",
        *srcs,
        "-o", bin_out,
    ]
    subprocess.check_call(cmd)
    verify_elf(readelf, bin_out)

    bin_sz = os.path.getsize(bin_out)
    print(f"[OK] Built {os.path.relpath(bin_out, repo)} ({bin_sz:,d} B / {bin_sz/1024:.1f} KB, 0 relocs, p_align>=0x4000)")
    print(f"     SHA256: {sha256_file(bin_out)}", flush=True)

    gyro_src = os.path.join(repo, "scripts", "gyrolog", "garnet_gyrolog.c")
    if os.path.isfile(gyro_src):
        gyro_out = os.path.join(repo, "module", "bin", "arm64", "garnet_gyrolog")
        clang34 = os.path.join(ndk_bin, "aarch64-linux-android34-clang" + (".cmd" if os.name == "nt" else ""))
        subprocess.check_call([
            clang34, "-Oz", "-flto", "-Wall", "-Wextra", "-Werror",
            "-fPIE", "-pie", "-fvisibility=hidden", "-fno-ident",
            "-ffunction-sections", "-fdata-sections",
            "-Wl,--gc-sections", "-Wl,--icf=all",
            "-Wl,-z,max-page-size=16384", "-Wl,--build-id=none", "-Wl,--strip-all",
            gyro_src, "-landroid", "-lm", "-o", gyro_out,
        ])
        verify_elf(readelf, gyro_out, require_zero_relocs=False)
        gsz = os.path.getsize(gyro_out)
        print(f"[OK] Built {os.path.relpath(gyro_out, repo)} ({gsz:,d} B / {gsz/1024:.1f} KB, PIE, p_align>=0x4000)")
        print(f"     SHA256: {sha256_file(gyro_out)}", flush=True)

    torch_src = os.path.join(repo, "scripts", "torch", "garnet_torchd.c")
    if os.path.isfile(torch_src):
        torch_out = os.path.join(repo, "module", "bin", "arm64", "garnet_torchd")
        clang34 = os.path.join(ndk_bin, "aarch64-linux-android34-clang" + (".cmd" if os.name == "nt" else ""))
        subprocess.check_call([
            clang34, "-Oz", "-flto", "-Wall", "-Wextra", "-Werror", "-Wshadow",
            "-fPIE", "-pie", "-fvisibility=hidden", "-fno-ident",
            "-ffunction-sections", "-fdata-sections",
            "-Wl,--gc-sections", "-Wl,--icf=all",
            "-Wl,-z,max-page-size=16384", "-Wl,--build-id=none", "-Wl,--strip-all",
            torch_src, "-o", torch_out,
        ])
        verify_elf(readelf, torch_out, require_zero_relocs=False)
        tsz = os.path.getsize(torch_out)
        print(f"[OK] Built {os.path.relpath(torch_out, repo)} ({tsz:,d} B / {tsz/1024:.1f} KB, PIE, p_align>=0x4000)")
        print(f"     SHA256: {sha256_file(torch_out)}", flush=True)

    if not args.no_zip:
        ver = read_module_version(os.path.join(repo, "module", "module.prop"))
        zip_out = args.out or os.path.join(repo, "dist", f"garnet-cam-tweaks-{ver}.zip")
        packager = os.path.join(repo, "scripts", "build_magisk_zip.py")
        subprocess.check_call([sys.executable, packager, "--module-dir", os.path.join(repo, "module"), "--out", zip_out])
        print(f"     SHA256: {sha256_file(zip_out)}")


if __name__ == "__main__":
    main()
