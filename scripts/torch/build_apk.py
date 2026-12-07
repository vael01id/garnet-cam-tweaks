#!/usr/bin/env python3
"""100% offline build, sign (same keystore cert for seamless upgrade) & verify GarnetTorchTile.apk R3."""
import glob
import hashlib
import os
import shutil
import subprocess
import zipfile

JDK_BIN = r"C:\Program Files\Java\graalvm-jdk-21.0.12+7.1\bin"
SDK = r"D:\dev\android-sdk"
BT = os.path.join(SDK, "build-tools", "36.0.0")
ANDROID_JAR = os.path.join(SDK, "platforms", "android-35", "android.jar")

AAPT2 = os.path.join(BT, "aapt2.exe")
D8 = os.path.join(BT, "d8.bat")
ZIPALIGN = os.path.join(BT, "zipalign.exe")
APKSIGNER = os.path.join(BT, "apksigner.bat")
DEXDUMP = os.path.join(BT, "dexdump.exe")
JAVAC = os.path.join(JDK_BIN, "javac.exe")


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def run(cmd, env=None):
    subprocess.check_call(cmd, env=env)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    repo = os.path.dirname(os.path.dirname(here))
    proj = os.path.join(here, "GarnetTorchTile")
    ks_path = os.path.join(here, "garnet_torch.jks")
    if not os.path.exists(ks_path):
        keytool = os.path.join(JDK_BIN, "keytool.exe")
        run([
            keytool, "-genkeypair", "-v",
            "-keystore", ks_path, "-storepass", "garnet300", "-keypass", "garnet300",
            "-alias", "garnet_torch", "-keyalg", "RSA", "-keysize", "2048",
            "-validity", "10000", "-dname", "CN=GarnetTorch,O=GarnetCamTweaks,C=ID",
        ])

    build = os.path.join(here, "_apk_build")
    if os.path.exists(build):
        shutil.rmtree(build)
    os.makedirs(build)

    env = os.environ.copy()
    env["JAVA_HOME"] = os.path.dirname(JDK_BIN)
    env["PATH"] = JDK_BIN + os.pathsep + env.get("PATH", "")

    res_zip = os.path.join(build, "res.zip")
    gen_dir = os.path.join(build, "gen")
    cls_dir = os.path.join(build, "classes")
    dex_dir = os.path.join(build, "dex")
    os.makedirs(gen_dir); os.makedirs(cls_dir); os.makedirs(dex_dir)

    run([AAPT2, "compile", "--dir", os.path.join(proj, "res"), "-o", res_zip], env=env)

    unaligned_apk = os.path.join(build, "base.apk")
    run([
        AAPT2, "link",
        "-I", ANDROID_JAR,
        "--manifest", os.path.join(proj, "AndroidManifest.xml"),
        "--java", gen_dir,
        "--min-sdk-version", "30",
        "--target-sdk-version", "35",
        "--version-code", "6",
        "--version-name", "3.0.0",
        "-o", unaligned_apk,
        res_zip,
    ], env=env)

    java_files = (
        glob.glob(os.path.join(proj, "src", "**", "*.java"), recursive=True)
        + glob.glob(os.path.join(gen_dir, "**", "*.java"), recursive=True)
    )
    run([
        JAVAC, "--release", "11", "-Xlint:all", "-Werror",
        "-classpath", ANDROID_JAR, "-d", cls_dir, *java_files,
    ], env=env)

    class_files = glob.glob(os.path.join(cls_dir, "**", "*.class"), recursive=True)
    run([
        D8, "--release", "--min-api", "30", "--lib", ANDROID_JAR,
        "--output", dex_dir, *class_files,
    ], env=env)

    merged_apk = os.path.join(build, "merged.apk")
    shutil.copy2(unaligned_apk, merged_apk)
    with zipfile.ZipFile(merged_apk, "a") as zf:
        zf.write(os.path.join(dex_dir, "classes.dex"), "classes.dex", compress_type=zipfile.ZIP_STORED)

    aligned_apk = os.path.join(build, "aligned.apk")
    run([ZIPALIGN, "-p", "-f", "4", merged_apk, aligned_apk], env=env)

    out_apk = os.path.join(repo, "module", "app", "GarnetTorchTile.apk")
    os.makedirs(os.path.dirname(out_apk), exist_ok=True)
    run([
        APKSIGNER, "sign",
        "--ks", ks_path,
        "--ks-pass", "pass:garnet300",
        "--key-pass", "pass:garnet300",
        "--ks-key-alias", "garnet_torch",
        "--v1-signing-enabled", "true",
        "--v2-signing-enabled", "true",
        "--v3-signing-enabled", "true",
        "--v4-signing-enabled", "false",
        "--out", out_apk,
        aligned_apk,
    ], env=env)

    run([ZIPALIGN, "-c", "-p", "4", out_apk], env=env)
    verify_out = subprocess.check_output([APKSIGNER, "verify", "--verbose", "--print-certs", out_apk], env=env, text=True)
    assert "Verifies" in verify_out
    badging = subprocess.check_output([AAPT2, "dump", "badging", out_apk], env=env, text=True)
    assert "versionCode='6'" in badging
    dex_out = subprocess.check_output([DEXDUMP, "-f", os.path.join(dex_dir, "classes.dex")], text=True)
    assert "class_defs_size" in dex_out

    shutil.rmtree(build)
    sz = os.path.getsize(out_apk)
    print(f"[OK] GarnetTorchTile.apk R3 (vCode=2): {sz:,d} B ({sz/1024:.1f} KB)")
    print(f"     SHA256: {sha256_file(out_apk)}")
    for ln in verify_out.splitlines():
        if "Verified using v3" in ln or "Signer #1 certificate SHA-256" in ln:
            print("    ", ln.strip())


if __name__ == "__main__":
    main()
