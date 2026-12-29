# PocketNT 汉化与定制

## 1. 这个项目已经自带简体中文，不需要补翻译

| 项 | 数值 |
| --- | --- |
| `values/strings.xml` 条目 | 240 |
| `values-b+zh+Hans` | 236 |
| `values-b+zh+Hant` | 236 |
| 差额 4 条 | `app_name`、`language_sign`、`help_discord`、`help_telegram`——均为 `translatable="false"` |

共 25 种语言（含 `zh-Hans`、`zh-Hant`），由 `xml/locales_config.xml` 声明；Android 13+ 可在系统设置里改应用语言（`Language.java` 用 `LocaleManager`）。CI 用 `scripts/check_tree.py` 强制“翻译完整、占位符一致、引号转义”，漏翻会让 CI 红。

因此在本项目里，“汉化”实际等于：改品牌、改措辞、加自己的文案，而不是补空缺翻译。

## 2. 做成自己的应用：四个层次

### A. 只换包名（可与官方版共存）

```bash
POCKETNT_APP_ID=com.example.pocketnt ./scripts/build_apk.sh
```

脚本会把 manifest 里的 `com.pocketnt.app.files` 换成 `<新ID>.files`（rootfs 的存储目录前缀），并用 `aapt2 --rename-manifest-package` 改包名。Java 类仍是 `com.pocketnt.app.*`（manifest 里 Activity 是全限定名），不影响启动。

### B. 换应用名与版本号

```xml
<string name="app_name" translatable="false">口袋NT</string>
```

`app_name` 标了 `translatable="false"`，只改 `values/` 一处就全局生效；`AndroidManifest.xml` 的 `versionName` 同步改，`versionCode` 往上加。

### C. 换图标

图标是纯 XML 矢量：`ic_launcher.xml`（adaptive-icon）引用 `ic_launcher_background.xml`、`ic_launcher_foreground.xml`，再加 `ic_launcher_monochrome.xml`（Android 13 主题图标）。最小改法只重写前景层，保持 `viewport 108`、中心 66×66 安全区。

### D. 加文案与功能入口

在 `values-b+zh+Hans/strings.xml` 增条时，同时在 `values/` 加同名英文条，否则 `check_tree.py` 报翻译缺失。功能入口可从 `Session.java` 多传一个内核参数入手，例如把手机目录挂成盘符：内核已支持 `--drive D=/sdcard=Phone`。

## 3. 发布（GPL-3.0 硬要求）

1. 保留 `LICENSE` 与版权声明，README 注明基于 `everettjf/PocketNT`。
2. 分发 APK 必须能拿到对应源码。
3. 改过的文件在提交信息或文件头标注。
4. 用自己的包名发布，不用 `com.pocketnt.app`。
5. 不要提交 Windows 镜像、DLL、EXE 或 APK：`check_tree.py` 会按魔数和 >3MB 直接判红，二进制应放 Release。
