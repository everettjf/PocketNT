#!/usr/bin/env python3
"""Build the optional keyboard APK; no main-app or native build is required.

Set ANDROID_HOME, JAVA_HOME and POCKETNT_KEYSTORE (the same key as PocketNT).
POCKETNT_KS_PASS and POCKETNT_KEY_ALIAS are optional. Output: build-keyboard-addon/.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parent.parent

def build():
    sdk = Path(os.environ["ANDROID_HOME"])
    version = lambda p: tuple(map(int, re.findall(r"\d+", p.name)))
    tools = max((sdk / "build-tools").iterdir(), key=version)
    platform = max((sdk / "platforms").glob("android-*"), key=version)
    suffix = ".exe" if os.name == "nt" else ""
    java = Path(os.environ["JAVA_HOME"]) / "bin"
    src = ROOT / "addons/keyboard"
    out = ROOT / "build-keyboard-addon"
    for name in ("gen", "classes", "dex"):
        directory = out / name
        if directory.exists():
            if not directory.resolve().is_relative_to(out.resolve()):
                raise ValueError("Build output directory escapes the add-on output")
            shutil.rmtree(directory)
        directory.mkdir(parents=True, exist_ok=True)
    jar = out / "android.jar"
    shutil.copyfile(platform / "android.jar", jar)
    def run(args):
        subprocess.run([str(a) for a in args], cwd=ROOT, check=True)
    run([tools / ("aapt2" + suffix), "compile", "--dir", src / "res", "-o", out / "resources.zip"])
    run([tools / ("aapt2" + suffix), "link", "-o", out / "base.apk", "-I", jar,
         "--manifest", src / "AndroidManifest.xml", "--java", out / "gen", out / "resources.zip"])
    sources = sorted((src / "src").rglob("*.java")) + sorted((out / "gen").rglob("*.java"))
    args = out / "sources.args"
    args.write_text("\n".join('"' + p.as_posix() + '"' for p in sources), encoding="utf-8")
    run([java / ("javac" + suffix), "--release", "17", "-encoding", "UTF-8", "-classpath", jar,
         "-d", out / "classes", "@" + str(args)])
    run([java / ("java" + suffix), "-cp", tools / "lib/d8.jar", "com.android.tools.r8.D8", "--release",
         "--min-api", "29", "--lib", jar, "--output", out / "dex"]
        + sorted((out / "classes").rglob("*.class")))
    versions = platform / "data/api-versions.xml"
    if versions.is_file():
        import sys
        run([sys.executable, ROOT / "scripts/check_api.py", tools / ("dexdump" + suffix),
             versions, out / "dex/classes.dex"])
    shutil.copyfile(out / "base.apk", out / "unsigned.apk")
    with zipfile.ZipFile(out / "unsigned.apk", "a", compression=zipfile.ZIP_DEFLATED) as apk:
        apk.write(out / "dex/classes.dex", "classes.dex")
    run([tools / ("zipalign" + suffix), "-f", "-p", "4", out / "unsigned.apk", out / "aligned.apk"])
    keystore = Path(os.environ["POCKETNT_KEYSTORE"])
    sign = [java / ("java" + suffix), "-jar", tools / "lib/apksigner.jar"]
    os.environ.setdefault("POCKETNT_KS_PASS", "android")
    alias = ["--ks-key-alias", os.environ["POCKETNT_KEY_ALIAS"]] if "POCKETNT_KEY_ALIAS" in os.environ else []
    run(sign + ["sign", "--ks", keystore, "--ks-pass", "env:POCKETNT_KS_PASS"] + alias
        + ["--out", out / "PocketNT-keyboard-addon.apk", out / "aligned.apk"])
    run(sign + ["verify", "--verbose", out / "PocketNT-keyboard-addon.apk"])
    print(out / "PocketNT-keyboard-addon.apk")

if __name__ == "__main__":
    build()
