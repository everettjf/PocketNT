# 中文文档（简体）

本目录下的三份中文文档，与英文文档并存，不替代任何一份：

| 文件 | 内容 |
| --- | --- |
| [CODEMAP-zh-Hans.md](CODEMAP-zh-Hans.md) | 代码地图：仓库骨架、运行时全景、seccomp 接管 `svc`、进程与 session、win32k、图形栈、shell、App 层、二次开发入口 |
| [BUILD-zh-Hans.md](BUILD-zh-Hans.md) | 在 Linux 上从零装工具链并出 APK，含两个真实踩坑（空值 `HTTP_PROXY` 弄崩 `sdkmanager`、主分支需 `platforms;android-37`） |
| [LOCALIZE-zh-Hans.md](LOCALIZE-zh-Hans.md) | 汉化现状与定制方法：为什么不需要补翻译、换应用名/包名/图标的四个层次、GPL-3.0 发布要求 |

两点让人少走弯路的事实：

1. 应用已经自带完整简体中文（`values-b+zh+Hans`，236/240 条，缺的 4 条是 `translatable="false"`），`scripts/check_tree.py` 在 CI 里强制“翻译必须完整”，所以没有翻译缺口。
2. 主分支已经用到 Android 17（API 37）的接口，只装 `platforms;android-36` 会在 `javac` 阶段报 `cannot find symbol: POINTER_CAPTURE_MODE_ABSOLUTE`。

这些文档是在实际读代码、实际编出一个 3.8MB 的 APK 之后写的，不是转述 README。
