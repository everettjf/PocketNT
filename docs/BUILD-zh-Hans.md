# PocketNT 打包 APK（Linux 实测）

项目**不用 Gradle**：`scripts/build_apk.sh` 用 `aapt2 + javac + d8 + zipalign + apksigner` 手工组包。

## 1. 依赖

| 组件 | 版本 | 说明 |
| --- | --- | --- |
| JDK | 21（Temurin） | 脚本用 `javac --release 17` |
| build-tools | 36.0.0 | `aapt2`、`d8` |
| platforms | android-37 | 主分支已用到 API 37 的 `View.POINTER_CAPTURE_MODE_ABSOLUTE`，装 android-36 会 `cannot find symbol` |
| NDK | 29.0.14206865 | CMake + Ninja，`ANDROID_ABI=arm64-v8a`，`ANDROID_PLATFORM=android-29` |
| Zig | 0.17.0 | 编 `pntshell.exe` 与三个 DLL |

## 2. 装工具链

```bash
export T=/home/user/toolchain && mkdir -p $T
curl -sSL -o $T/jdk21.tar.gz "https://api.adoptium.net/v3/binary/latest/21/ga/linux/x64/jdk/hotspot/normal/eclipse"
mkdir -p $T/jdk21 && tar xzf $T/jdk21.tar.gz -C $T/jdk21 --strip-components=1

cd /tmp
curl -sSLO https://dl.google.com/android/repository/build-tools_r36_linux.zip
curl -sSLO https://dl.google.com/android/repository/platform-37.0_r02.zip
curl -sSLO https://dl.google.com/android/repository/android-ndk-r29-linux.zip
SDK=$T/android-sdk; mkdir -p $SDK/build-tools $SDK/platforms $SDK/ndk
unzip -q build-tools_r36_linux.zip -d x_bt && mv x_bt/* $SDK/build-tools/36.0.0
unzip -q platform-37.0_r02.zip    -d x_p  && mv x_p/* $SDK/platforms/android-37
unzip -q android-ndk-r29-linux.zip -d x_ndk && mv x_ndk/android-ndk-r29 $SDK/ndk/29.0.14206865

python3 -m pip install --target $T/pyzig --upgrade ziglang==0.17.0
printf '#!/bin/sh\nexec "%s" "$@"\n' "$(find $T/pyzig -name zig -type f | head -1)" > $T/bin/zig
chmod +x $T/bin/zig && $T/bin/zig version
```

**坑：`sdkmanager` 报 `MalformedURLException: no protocol:`** 环境里存在空值的 `HTTP_PROXY`/`HTTPS_PROXY`（不是未设置，而是空串）。先 `unset HTTP_PROXY HTTPS_PROXY http_proxy https_proxy ALL_PROXY all_proxy PROXY`；仍拉不到清单就直接下上面的 zip（`repository2-3.xml` 可查版本对应）。

**坑：下载龟速** 有代理链路时单连接可能被限速；同一文件用前台单线程 `curl` 反而能到 20–29MB/s。

## 3. 出包

```bash
export JAVA_HOME=$T/jdk21 ANDROID_HOME=$T/android-sdk ANDROID_NDK_HOME=$T/android-sdk/ndk/29.0.14206865
export PATH="$JAVA_HOME/bin:$T/bin:$ANDROID_HOME/platform-tools:$PATH"
mkdir -p ~/.android && keytool -genkeypair -keystore ~/.android/debug.keystore -storepass android -keypass android \
  -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10900 -dname "CN=Android Debug,O=Android,C=US"
./scripts/build_apk.sh        # → build-apk/PocketNT.apk
```

内部顺序：`build_kernel.sh`（CMake/Ninja）→ 有 zig 就跑 `build_shell.sh`/`build_driver.sh` → `aapt2` → `javac --release 17` → `d8 --min-api 26` → 拷 `.so` 与 assets → `llvm-strip` → `zipalign` → `apksigner`。

## 4. 两个开关

```bash
POCKETNT_RELEASE=1 ./scripts/build_apk.sh                    # 正式包
POCKETNT_APP_ID=com.example.pocketnt ./scripts/build_apk.sh    # 换包名，可与官方版共存
```

## 5. 实测（Linux 2 核）

| 阶段 | 耗时 |
| --- | --- |
| 内核 124 个目标 | 约 5 分钟 |
| Zig 首次编 shell/driver（含 libc/libc++） | 约 30 分钟，有 cache 后约 2 分钟 |
| 最终 APK | 3.8MB |
