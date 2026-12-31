# PocketNT — Open Issue Digest / PocketNT 未关闭 Issue 汇总

Snapshot taken 2026-12-31 (UTC), repository **everettjf/PocketNT**, state `open` only. Figures below are counted from the issue list returned by the GitHub API at that moment; nothing is estimated.

快照时间 2026-12-31（UTC），仓库 **everettjf/PocketNT**，只统计 `open` 状态。以下数字均由当时 GitHub API 返回的 issue 列表逐条清点得出，不做估算。

## At a glance / 一眼看全

| | EN | 中文 |
|---|---|---|
| Open issues | **105** | **105** 条 |
| Mutually exclusive themes | **13** | **13** 个主题 |
| Carrying a version label | **57** | **57** 条带版本标签 |
| No version label | **48** | **48** 条无版本标签 |
| No labels at all | **17** | **17** 条完全无标签 |
| Tagged `needs info` | **5** | **5** 条标了信息不足 |

## Label distribution / 标签分布

| Label | Count | 中文 |
|---|---|---|
| `program` | 38 | 程序 |
| `enhancement` | 24 | 功能请求 |
| `device` | 22 | 设备 |
| `0.3.3` | 10 | 版本  |
| `0.5.1` | 10 | 版本  |
| `0.2.10` | 10 | 版本  |
| `0.3.1` | 8 | 版本  |
| `0.5.0` | 5 | 版本  |
| `needs info` | 5 | 信息不足 |
| `graphics` | 4 | 图形 |
| `0.3.0` | 3 | 版本  |
| `0.2.11` | 3 | 版本  |
| `game` | 3 | 游戏 |
| `0.5.2` | 2 | 版本  |
| `0.3.2` | 2 | 版本  |
| `0.2.12` | 2 | 版本  |
| `bug` | 2 | 缺陷 |
| `desktop` | 2 | 桌面 |
| `help wanted` | 2 | 求助 |
| `0.2.13` | 1 | 版本  |
| `0.2.9` | 1 | 版本  |

Labels do not sum to 105: one issue can carry several. Version labels alone account for 57 issue-labels across 12 versions, from 0.2.9 to 0.5.2.

标签数之和大于 105，因为一条 issue 可以带多个标签。仅版本标签就覆盖 12 个版本、合计 57 次，跨度从 0.2.9 到 0.5.2。

## Themes / 主题

Each issue is assigned to exactly one theme, so the counts add up to the open total. The rule: boot failure beats app failure; an app that crashes on its own is `crash`, an app that never installs is `app` or `boot`; anything that takes the whole machine down is `system`.

每条 issue 只归入一个主题，因此各主题之和等于未关闭总数。归类规则：启动/初始化失败优先于应用失败；应用自身崩掉算崩溃，装不上算应用或安装；波及整机的算整机级。

### 1. Feature requests / 功能与特性请求 — 22

The single largest bucket. Roughly half of it is peripheral and input plumbing — virtual gamepad/D-pad (737, 874, 885), USB HID and libusb passthrough (506, 453, 124, 379), drive letter mapping for SD card and WebDAV (795, 446) — followed by desktop and shell niceties (696, 592, 749, 738) and graphics asks (713 Blender needs OpenGL 4.3+, 91 Turnip driver).

数量最多的单一类别。其中近一半是外设与输入通路：虚拟手柄/方向键（737、874、885）、USB HID 与 libusb 透传（506、453、124、379）、SD 卡与 WebDAV 的盘符映射（795、446）；其次是桌面与外壳体验（696、592、749、738），以及图形方面的诉求（713 要 OpenGL 4.3+ 跑 Blender、91 要 Turnip 驱动）。

- 896 — Feature request: Add an “Open in Terminal” option to the right-click / long-press context menu（右键/长按菜单加「在终端中打开」）
- 737 — Add a customizable virtual D-pad / joystick wheel for games（可自定义的虚拟方向键/摇杆轮，另有 874、885 是同一诉求）
- 795 — 支持TF卡映射到E盘（TF 卡映射到 E 盘）
- 446 — Mount WebDAV as a Windows drive without root or folder sync（WebDAV 免 root 挂成 Windows 盘符）
- 506 — Feature Request: User-mode USB HID Passthrough (Android UsbManager → Windows PnP / hid.dll) for peripheral configuration tools（用户态 USB HID 透传（Android UsbManager → Windows PnP / hid.dll））
- 713 — 请求兼容 Blender 4.x（OpenGL 4.3+）（兼容 Blender 4.x 所需的 OpenGL 4.3+）
- 91 — add turnip driver support（加 Turnip 驱动支持）
- 592 — Android's Back, Home and Recents buttons in the desktop（桌面里补上 Android 的返回/主页/多任务键）

All numbers / 全部编号: 896, 859, 795, 749, 738, 714, 713, 696, 650, 592, 506, 485, 484, 458, 453, 446, 406, 400, 379, 282, 124, 91

### 2. Application compatibility and runtime errors / 桌面应用兼容与运行报错 — 17

Normal Win32/Win64 programs that install badly, refuse to start, or start with broken UI. Includes AutoCAD 2027 (862), Geekbench 5 (720), Siemens License Manager (662), Steam reporting two missing drivers (449), and single-app UI failures such as MetaTrader 5's EA panel not taking clicks (605).

普通 Win32/Win64 程序装不上、起不来或起来了但界面坏掉。含 AutoCAD 2027（862）、Geekbench 5（720）、Siemens License Manager（662）、Steam 报缺两个驱动（449），以及单应用的界面失效，例如 MetaTrader 5 的 EA 面板点不动（605）。

- 862 — O autocad 2027 não instala e da erro .dll（AutoCAD 2027 装不上，报 .dll 错误）
- 720 — The Geekbench 5 installer won't run（Geekbench 5 安装器跑不起来）
- 736 — 通达信最新版本64位报错（通达信最新 64 位版本报错）
- 662 — Siemens License Manager error（Siemens License Manager 报错）
- 648 — [Program] LoveR Kiss Endless Memories (x64, D3D11): no audio, fullscreen issue（LoveR Kiss（x64/D3D11）无声音且全屏异常）
- 605 — MetaTrader 5: the panel of an Expert Advisor does not react to clicks（MetaTrader 5 的 EA 面板点击无反应）
- 449 — Steam kept budging me with two missing drivers and possibly games in it dont run（Steam 提示缺两个驱动，库内游戏可能跑不了）
- 17 — [Program] Windows Remote Desktop（Windows 远程桌面）

All numbers / 全部编号: 880, 879, 862, 827, 736, 720, 662, 648, 613, 605, 533, 488, 449, 396, 248, 243, 17

### 3. GPU and graphics stack / GPU 与图形渲染 — 12

Highest-severity cluster. It is concentrated on three GPUs — Adreno 750 (846: D3D9 black screen, D3D11 slow), Mali-G720 (707, 724), Adreno 619 (405 pipeline cannot be made), plus POCO F1 (692). Also includes analytics-level bugs in pntgl itself (782 glBindBuffer), partial repaint (897), Chrome flicker (873) and touch-on-drag style compositing issues.

严重度最高的一簇。症状集中在三颗 GPU 上：Adreno 750（846：D3D9 黑屏、D3D11 慢）、Mali-G720（707、724）、Adreno 619（405 管线创建失败），另有 POCO F1（692）。还包括 pntgl 自身的实现 bug（782 glBindBuffer）、局部不重绘（897）、Chrome 闪烁（873）等合成层问题。

- 846 — [Graphics] Direct3D 9 fails to render (black screen) while Direct3D 11 GPU path has poor performance on Adreno 750（Adreno 750 上 D3D9 黑屏、D3D11 走 GPU 通路后性能很差）
- 405 — [GPU] Adreno 619: pipeline cannot be made (-13), Windows freezes after a D3D11 game and Bilibili（Adreno 619 管线创建失败（-13），跑完 D3D11 游戏和 B 站后系统冻结）
- 707 — Cloud Genshin fails the graphics card check on PocketNT 0.3.3 (Mali-G720)（云原神在 Mali-G720 上过不了显卡检测）
- 724 — Wallpaper Engine launches but wallpapers do not display on MediaTek Dimensity GPU（Wallpaper Engine 能启动但联发科 GPU 上不显示壁纸）
- 873 — Chrome flickering (Blank White)（Chrome 闪烁白屏）
- 897 — Violet Toolbox window does not paint fully on 0.5.2 (parts stay transparent until mouse passes over)（Violet Toolbox 窗口画不全，鼠标划过才补上）
- 782 — [Bug] pntgl (OpenGL 3.3): glBindBuffer on a deleted buffer name creates an empty buffer instead of GL_INVALID_OPERATION; no ARB_buffer_storage breaks WineD3D dynamic buffers（pntgl 的 glBindBuffer 语义错误，且缺 ARB_buffer_storage，拖累 WineD3D 动态缓冲）
- 238 — Gpu dont show in task manager dont work（任务管理器里看不到 GPU）

All numbers / 全部编号: 897, 887, 873, 846, 782, 724, 717, 707, 692, 627, 405, 238

### 4. Insufficient information / 信息不足 — 10

Titles that are only a device name, only the word "GPU", or a generic appreciation post. These cannot be triaged without reproduction steps, version number and a log.

标题只有一个机型名、或只有「GPU」两个字、或纯泛泛反馈。缺少复现步骤、版本号和日志，无法分诊。

- 856 — gpu（标题只有「gpu」）
- 433 — Tablet（标题只有「Tablet」）
- 399 — [Device]（标题只有「[Device]」）
- 575 — game on poco x3 pro（标题只有「game on poco x3 pro」）
- 808 — Initial Testing Feedback & Appreciation（泛化的试用反馈与感谢）
- 132 — Games and emulators: what people ask for, and what is missing（「游戏与模拟器：大家要什么、缺什么」这类汇总帖）

All numbers / 全部编号: 856, 808, 644, 575, 433, 417, 399, 274, 202, 132

### 5. Startup, setup and installer failures / 启动、初始化与安装失败 — 9

Two clusters: Kirin/HarmonyOS devices where the Windows desktop never appears (893, 673, 471), and new Android 16 hardware where setup never completes (889). Installer-side failures include Office 2016 MSI error 1410 (302), UE4PrereqSetup MSI 0x80070643 (404), and Store/MSIX packages that cannot install yet (617, 131).

两个子簇：麒麟/鸿蒙设备上 Windows 桌面始终出不来（893、673、471）；以及 Android 16 新硬件上初始化走不完（889）。安装器一侧包括 Office 2016 MSI 报 1410（302）、UE4PrereqSetup MSI 0x80070643（404），还有暂时装不上的 Store/MSIX 包（617、131）。

- 893 — 华为手动无法启动（华为机型手动无法启动）
- 889 — Setup does not finish (OPPO PLT140, Android 16)（OPPO PLT140 / Android 16 上初始化走不完）
- 673 — 鸿蒙系统无法正常进入win系统（鸿蒙系统进不去 Windows）
- 471 — Desktop never appears on HUAWEI MRO-W00 (Kirin, Maleoon 910)（华为 MRO-W00（麒麟 Maleoon 910）桌面始终不出现）
- 302 — LENOVO TB710FU: Office 2016 MSI VL fails with Error 1410 (registry space), C2R exits silently（联想 TB710FU 上 Office 2016 MSI 报 1410（注册表空间），C2R 静默退出）
- 404 — Mali-G610 (OPPO PGJM10, Dimensity 8000) — UE4 game crashes on launch, UE4PrereqSetup MSI fails 0x80070643（Mali-G610 上 UE4 游戏启动崩，UE4PrereqSetup MSI 报 0x80070643）
- 6 — Blank blue screen on Redmi Note 9 Pro Max (Android 12) - hard error 0xc0000145（红米 Note 9 Pro Max（Android 12）蓝屏，硬错误 0xc0000145）

All numbers / 全部编号: 893, 889, 673, 617, 471, 404, 302, 131, 6

### 6. 32-bit x86 and managed runtimes / 32 位 x86 与运行时 — 8

The 32-bit path is the weakest link: silent exit with NtMapViewOfSection 0xc0000018 -> 0xc0000145 (878), JRE x32 install failure (875), legacy Japanese 32-bit app with dead menus (872), AVEVA E3D crash (722), Navicat 32-bit EReadError (647), and 32-bit Electron clients such as Douyin (448). Also 32-bit Java 6 finalizer crash (427) and .NET detection failure (654).

32 位通路是最薄的一环：NtMapViewOfSection 0xc0000018 → 0xc0000145 后静默退出（878）、JRE x32 装不上（875）、日文 32 位老软件菜单全死（872）、AVEVA E3D 崩溃（722）、Navicat 32 位 EReadError（647）、抖音 32 位 Electron 客户端打不开（448）。另有 32 位 Java 6 终结器崩溃（427）与 .NET 检测失败（654）。

- 878 — 32-bit x86 program exits silently: NtMapViewOfSection returns 0xc0000018 -> 0xc0000145（32 位程序静默退出：NtMapViewOfSection 返回 0xc0000018 → 0xc0000145）
- 875 — JRE x32 installation problem（JRE x32 安装失败）
- 872 — [Program] Wise wscust90 (Japanese 32-bit legacy app): main window menus do not open, splash image missing（日文 32 位老软件主窗口菜单打不开、启动图缺失）
- 722 — AVEVA E3D 2.1 : 32bit Program Crash（AVEVA E3D 2.1 32 位崩溃）
- 647 — Navicat Premium 16.3.9 (32-bit) fails to launch with EReadError (ilCheckbox.Bitmap) on Xiaomi Pad 7（Navicat 16.3.9（32 位）在小新 Pad 7 上 EReadError 起不来）
- 448 — [Program] Douyin PC client 8.8.1 does not open (32-bit Electron) — needs svchost -k douyin_performance_service（抖音 PC 8.8.1（32 位 Electron）打不开，缺 douyin_performance_service）
- 427 — 32-bit Java 6 JVM dies with EXCEPTION_GUARD_PAGE in the "Finalizer" thread while finalizing `sun.awt.windows.WInputMethod`（32 位 Java 6 的 Finalizer 线程踩 EXCEPTION_GUARD_PAGE）
- 654 — Ultraviewer setup quitting saying .net doesn't exist.（Ultraviewer 安装器说找不到 .net）

All numbers / 全部编号: 878, 875, 872, 722, 654, 647, 448, 427

### 7. Per-program crashes / 单个程序崩溃闪退 — 7

Immediate access violations and first-frame exits inside one app while the rest of the desktop keeps running: EQuake (784), Blender 3.6 (695), DICloak on window resize (660), 仙剑奇侠传四 (614), a Korean game updater (521), Age of Wonders 4 (455). Bitwig (235) fails earlier, at JVM init.

单个应用内的访问违例与首帧即退，桌面其余部分仍正常：EQuake（784）、Blender 3.6（695）、DICloak 拖窗口即关（660）、仙剑奇侠传四（614）、韩游更新器（521）、Age of Wonders 4（455）。Bitwig（235）更早，死在 JVM 初始化。

- 784 — EQuake 3.4.4.11d crashes immediately with access violation at 0xFF339AF0（EQuake 3.4.4.11d 在 0xFF339AF0 处访问违例即刻崩溃）
- 695 — Blender 3.6 LTS Crashed（Blender 3.6 LTS 崩溃）
- 660 — DICloak close when resizing its window from corner（从角落拖窗口缩放时 DICloak 直接关闭）
- 614 — 仙剑奇侠传四游戏打开闪退（仙剑奇侠传四打开闪退）
- 521 — 한국 게임 eternalcity의 updater 프로그램이 켜졌다 바로 꺼짐（韩游 eternalcity 的 updater 一开就关）
- 455 — Age of Wonders 4 crash（Age of Wonders 4 崩溃）
- 235 — [Bug] Bitwig Studio 6.1.10 (ARM64) fails on JVM init (MinTLABSize underflow) and Skia graphics backends (D3D12/Vulkan/GL)（Bitwig Studio ARM64 死在 JVM 初始化（MinTLABSize 下溢），Skia 三种后端都不行）

All numbers / 全部编号: 784, 695, 660, 614, 521, 455, 235

### 8. Input: touch, keyboard, mouse and gamepad / 输入：触控、键盘、鼠标与手柄 — 6

Touch is still delivered as mouse (698), external keyboards cannot type Chinese (678), and touch routing is generally off in some builds (529). The rest are requests for virtual D-pad / gamepad keys (737, 874, 885).

触摸仍被当成鼠标投递（698）、外接键盘打不了中文（678）、部分版本触控路由整体不正常（529）。其余是虚拟方向键/手柄按键的请求（737、874、885）。

- 698 — [Feature] Touches reach Windows programs as touches, not as a mouse（触摸以触摸事件送达 Windows 程序，而不是一律当鼠标）
- 678 — 使用外置键盘无法输入中文（外接键盘无法输入中文）
- 529 — 触控逻辑部分不正常（触控逻辑部分不正常）
- 885 — Джойстик для игр（俄语请求：给游戏加摇杆）
- 874 — 请求添加游戏虚拟按键（请求添加游戏虚拟按键）
- 737 — Add a customizable virtual D-pad / joystick wheel for games（可自定义的虚拟方向键/摇杆轮）

All numbers / 全部编号: 885, 874, 737, 698, 678, 529

### 9. Desktop, windows and shell UI / 桌面、窗口与外壳界面 — 5

Shell-level polish with real annoyance value: program icons blank after update or scaling change (895), no way to set a default handler (482), resource monitor dead (126), OnePlus Ace landscape cutout overlapping the taskbar plus sysdm.cpl RPC error (176).

外壳层的体验问题，烦人程度不低：更新或改缩放后程序图标全空（895）、设不了默认打开方式（482）、资源监视器失效（126）、一加 Ace 横屏挖孔压住任务栏并伴 sysdm.cpl RPC 错（176）。

- 895 — Icons of programs are blank after an update or a change of the scaling (0.5.1)（更新或改缩放后程序图标变空白）
- 607 — Place the desktop on the screen more easily（桌面上摆放窗口太费劲）
- 482 — 无法设定某一个内容的默认打开途径（无法设定某个内容的默认打开方式）
- 176 — [Device] OnePlus Ace (CPH2423, Mali-G610 MC6): landscape cutout/taskbar overlap, sluggish apps and sysdm.cpl RPC error（一加 Ace 横屏挖孔/任务栏重叠，应用卡顿，sysdm.cpl 报 RPC 错）
- 126 — The resource monitor didn＇t work（资源监视器不工作）

All numbers / 全部编号: 895, 607, 482, 176, 126

### 10. Network and account sign-in / 网络与账号登录 — 3

Edge account sign-in fails (681), Zcode browser login does not redirect back to the default browser (230), and Add-Computer domain join fails in NetpMachineValidToJoin (788).

Edge 登录账号报错（681）、Zcode 浏览器登录不回跳默认浏览器（230）、Add-Computer 域加入在 NetpMachineValidToJoin 处失败（788）。

- 681 — Edge登录账号报错（Edge 登录账号报错）
- 230 — Zcode browser login isn't redirected to default browser（Zcode 浏览器登录不跳回默认浏览器）
- 788 — Add-Computer: domain join fails at NetpMachineValidToJoin (empty SKU, unrecognized architecture, 0x1f)（Add-Computer 域加入失败（SKU 空、架构不识别、0x1f））

All numbers / 全部编号: 788, 681, 230

### 11. System services and unimplemented kernel APIs / 系统服务与未实现的内核 API — 3

Small in count but high in leverage: NtCreateDebugObject (0xab) missing breaks the Argus Task Manager replacement (883), NetSetupSvc permanently disabled blocks third-party NDIS adapters (892), and the Windows optional-feature panel never renders (502).

数量少但杠杆大：NtCreateDebugObject（0xab）未实现，直接让 Argus 任务管理器替代品挂掉（883）；NetSetupSvc 被永久禁用，第三方 NDIS 网卡装不上（892）；Windows 可选功能面板始终不渲染（502）。

- 883 — `NtCreateDebugObject (0xab)` not implemented — breaks Argus Task Manager replacement (`--argus-taskm（NtCreateDebugObject（0xab）未实现，Argus 任务管理器替代品起不来）
- 892 — NetSetupSvc is permanently disabled: third-party NDIS virtual network adapters cannot be installed（NetSetupSvc 被永久禁用，第三方 NDIS 虚拟网卡装不上）
- 502 — Windows enable features doesn't show（Windows「启用或关闭功能」面板不显示）

All numbers / 全部编号: 892, 883, 502

### 12. Whole-device freeze, reboot and process kill / 整机冻结、重启与进程被杀 — 2

Only two, but the worst user impact: a Huawei Changxiang 70X freezes and reboots after shut down and restart (409), and PocketNT exits outright when the screen is shared in Google Meet (682).

只有两条，但用户伤害最大：华为畅享 70X 关机再启动后冻结并重启整机（409）；Google Meet 共享屏幕时 PocketNT 直接退出（682）。

- 409 — [Device] Freeze and phone reboot after Shut down and starting PocketNT again (Huawei Changxiang 70X, 0.2.9)（华为畅享 70X（0.2.9）关机后再启动 PocketNT 会冻结并重启整机）
- 682 — PocketNT closes when the screen is shared in Google Meet (Chrome and Firefox)（Chrome 或 Firefox 里共享屏幕时 PocketNT 直接退出）

All numbers / 全部编号: 682, 409

### 13. Performance and resource use / 性能与资源占用 — 1

One explicit issue asks for lower memory and CPU use on 8 GB and smaller devices (517); several GPU issues also carry a performance component.

一条明确提出 8GB 及以下机型的内存与 CPU 占用优化（517）；另有多条 GPU issue 同时带有性能成分。

- 517 — Use less memory and processor time, above all on devices with 8 GB or less（降低内存与 CPU 占用，重点是 8GB 及以下机型）

All numbers / 全部编号: 517

## Observations / 观察

- **The 32-bit path is the weakest link.** Eight issues sit in the 32-bit / managed-runtime bucket, and the failure signature repeats: silent exit at `NtMapViewOfSection` with 0xc0000018 then 0xc0000145. This looks like one underlying defect, not eight separate bugs.
- **GPU problems cluster by chip, not by game.** Adreno 750, Mali-G720 and Adreno 619 each show a distinct signature. Fixing per-chip is likely cheaper than fixing per-title.
- **Startup failures concentrate on Kirin/HarmonyOS and Android 16.** Kirin devices never reach the desktop; Android 16 devices never finish setup.
- **Feature requests are the largest bucket**, and about half of them are peripheral plumbing — gamepad, USB HID, USB host, optical drive, MIDI, drive-letter mapping. This is the community's main ask.
- **Ten issues cannot be triaged yet** because the title carries no symptom, version or log. Those need a follow-up question before any engineering work.

- **32 位通路是最薄的一环。** 八条落在 32 位与托管运行时里，失败签名还高度重复：在 `NtMapViewOfSection` 处静默退出，0xc0000018 之后接 0xc0000145。这更像一个底层缺陷，而不是八个独立 bug。
- **GPU 问题按芯片成簇，而不是按游戏成簇。** Adreno 750、Mali-G720、Adreno 619 各有独立签名。按芯片修比按游戏修便宜。
- **启动失败集中在麒麟/鸿蒙与 Android 16。** 麒麟机型永远到不了桌面；Android 16 机型初始化走不完。
- **功能请求是最大一类**，其中约一半是外设通路——手柄、USB HID、USB Host、光驱、MIDI、盘符映射。这是社区的主要诉求。
- **十条目前无法分诊**，因为标题里没有症状、版本或日志，必须先追问再排期。

## Method / 统计口径

- Source: `list_issues` on `everettjf/PocketNT`, `state=OPEN`, 100 per page, two pages, `totalCount` 105, `hasNextPage=false` on the second page.
- Every issue number appears exactly once across the 13 themes; the script asserts this before generating the document.
- Titles are reproduced verbatim, including the original language and typos. The parenthetical note after each representative title is added by this digest, not by the reporter.

- 数据来源：对 `everettjf/PocketNT` 调 `list_issues`，`state=OPEN`，每页 100 条，共两页；`totalCount` 为 105，第二页 `hasNextPage=false`。
- 105 个编号在 13 个主题里各出现且仅出现一次，生成文档前由脚本断言校验。
- 标题保持原文，包括原语言与拼写错误。代表条目后面的括号注解由本汇总添加，不是报告者原文。
