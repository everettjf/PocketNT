# PocketNT — Open Issue Digest / PocketNT 未关闭 Issue 汇总

Snapshot 2027-01-01 (UTC), **everettjf/PocketNT**, `state=open` only. Every figure below is counted from the issue list returned by the API at that moment; nothing is estimated.

快照时间 2027-01-01（UTC），仓库 **everettjf/PocketNT**，只统计 `open` 状态。以下数字全部由当时 API 返回的 issue 列表逐条清点得出，不做估算。

## At a glance / 一眼看全

| | EN | 中文 |
|---|---|---|
| Open issues | **169** | **169** 条 |
| Change vs 2026-12-31 snapshot | **+64** | **+64** 条 |
| Mutually exclusive themes | **13** | **13** 个主题 |
| With a version label | **105** | **105** 条带版本标签 |
| Without version label | **64** | **64** 条无版本标签 |
| No labels at all | **19** | **19** 条完全无标签 |
| Tagged `needs info` | **5** | **5** 条标了信息不足 |

## Label distribution / 标签分布

| Label | Count | 中文 |
|---|---|---|
| `program` | 60 | 程序 |
| `device` | 41 | 设备 |
| `enhancement` | 39 | 功能请求 |
| `0.5.6` | 21 | 版本 |
| `0.5.2` | 12 | 版本 |
| `0.3.1` | 10 | 版本 |
| `0.5.5` | 9 | 版本 |
| `0.3.3` | 9 | 版本 |
| `0.5.1` | 9 | 版本 |
| `0.5.3` | 8 | 版本 |
| `graphics` | 8 | 图形 |
| `0.2.10` | 8 | 版本 |
| `game` | 6 | 游戏 |
| `needs info` | 5 | 信息不足 |
| `bug` | 4 | 缺陷 |
| `0.5.0` | 4 | 版本 |
| `desktop` | 3 | 桌面 |
| `0.3.0` | 3 | 版本 |
| `0.2.11` | 3 | 版本 |
| `0.5.7` | 2 | 版本 |
| `0.3.2` | 2 | 版本 |
| `0.2.12` | 2 | 版本 |
| `0.2.13` | 2 | 版本 |
| `help wanted` | 2 | 求助 |
| `input` | 1 | 输入 |
| `0.2.9` | 1 | 版本 |

Version labels cover 105 issues across 16 versions; `0.5.6` alone accounts for 21, and `0.5.7` already has 2.

版本标签覆盖 16 个版本、共 105 次；仅 `0.5.6` 就占 21 条，刚出的 `0.5.7` 已有 2 条。

## Themes / 主题

One issue, one theme, so the counts sum to the open total. Routing rule: a boot or setup failure outranks an app failure; a program that dies by itself is `crash`; anything that takes the device down is `system`; 32-bit and bitness errors go to `x86` even when the visible symptom is a crash.

每条 issue 只归一个主题，故合计等于未关闭总数。分派规则：启动/初始化失败优先于应用失败；程序自己死算崩溃；波及整机算整机级；32 位与位数错误一律归 `x86`，即使表面症状是崩溃。

### 1. Feature requests / 功能与特性请求 — 35

Still the largest theme, and still dominated by peripheral plumbing: OpenGL/WGL for Minecraft (1024), USB Ethernet and serial (1006), USB HID passthrough (506), USB host (453), optical drive (124), MIDI (379), SD card and WebDAV drive letters (795, 446). The rest is shell polish — taskbar pinning and middle-click (1059), battery and notifications in the taskbar (968), gamepad layout import/export (1010), native volume icon (987).

仍是最大一类，且仍以外设通路为主：Minecraft 需要的 OpenGL/WGL（1024）、USB 网卡与串口（1006）、USB HID 透传（506）、USB Host（453）、光驱（124）、MIDI（379）、SD 卡与 WebDAV 盘符（795、446）。其余是外壳细节：任务栏固定与中键（1059）、任务栏电池与通知（968）、手柄布局导入导出（1010）、原生音量图标（987）。

- 1024 — Add OpenGL / WGL support for games (e.g., Minecraft Java Edition)（OpenGL/WGL 支持，Minecraft Java 版要跑）
- 1006 — Feature request: USB Ethernet (USB-C to RJ45) and USB-serial (COM) support for field device debugging（USB 网卡（USB-C 转 RJ45）与 USB 串口）
- 506 — Feature Request: User-mode USB HID Passthrough (Android UsbManager → Windows PnP / hid.dll) for peripheral configuration tools（用户态 USB HID 透传）
- 795 — 支持TF卡映射到E盘（TF 卡映射到 E 盘）
- 1059 — [Feature request] Add Customizable Taskbar App Pinning and Middle-Click Support（任务栏固定应用与中键支持）
- 968 — Battery and notifications in the taskbar（任务栏显示电池与通知）

All numbers / 全部编号: 1064, 1059, 1038, 1024, 1021, 1013, 1011, 1010, 1006, 987, 969, 968, 939, 896, 859, 795, 749, 738, 714, 713, 696, 650, 592, 506, 485, 484, 458, 453, 446, 406, 400, 379, 282, 124, 91

### 2. Application compatibility and runtime errors / 桌面应用兼容与运行报错 — 33

Win32/Win64 programs that install badly, hang, or show a broken UI. New entries are mostly runtime and service-level: Windows App Runtime (1053), Edge updater (992), Rustcord losing its session (1043), BitDesk named-pipe access (1028), Roblox Studio hanging while Rusty Files reports OOM (1048), plus AutoCAD 2027 (862) and Linux .msi installers (1070).

Win32/Win64 程序装不上、卡住或界面坏掉。新增的多是运行时与服务层：Windows App Runtime（1053）、Edge 更新器（992）、Rustcord 重启后丢登录（1043）、BitDesk 命名管道被拒（1028）、Roblox Studio 挂起而 Rusty Files 报内存不足（1048），另有 AutoCAD 2027（862）与 Linux 版 .msi（1070）。

- 862 — O autocad 2027 não instala e da erro .dll（AutoCAD 2027 装不上，报 .dll 错误）
- 1070 — Linux x64: .msi installers, such as Google Chrome's, do not install（Linux x64 版上 .msi 安装包（如 Chrome）装不上）
- 950 — Fightcade 2 setup fails with R6034 in fcade-upd.exe and python27.dll LoadLibrary error (Honor Magic 6 Pro)（Fightcade 2 安装报 R6034，python27.dll 加载失败）
- 1048 — Xiaomi 14T works great; Roblox Studio hangs, Rusty Files reports out of memory（小米 14T 整体可用，但 Roblox Studio 挂起、Rusty Files 报内存不足）
- 1028 — BitDesk reports offline despite successful server connectivity — Named Pipe IPC access denied（BitDesk 服务端连通却显示离线，命名管道 IPC 被拒）
- 605 — MetaTrader 5: the panel of an Expert Advisor does not react to clicks（MT5 的 EA 面板点击无反应）

All numbers / 全部编号: 1077, 1075, 1070, 1054, 1050, 1048, 1044, 1043, 1033, 992, 989, 980, 974, 950, 948, 935, 934, 880, 879, 862, 736, 720, 680, 662, 648, 613, 605, 533, 449, 396, 248, 243, 17

### 3. GPU and graphics stack / GPU 与图形渲染 — 22

Second largest and the most structural. Same three chips as last time — Adreno 750 (846), Mali-G720 (707), Adreno 619 (405) — now joined by Mali-G78 (900), Adreno 640 (932), Mali-G615 (1038) and Tecno/Unisoc devices (973). Two new entries read like roadmap items rather than bug reports: selectable host Vulkan driver plus parallel pipeline creation (1067) and WebGL/3D missing in Firefox (1034).

第二大，也是最结构性的一类。仍是那三颗芯片：Adreno 750（846）、Mali-G720（707）、Adreno 619（405），新增 Mali-G78（900）、Adreno 640（932）、Mali-G615（1038）与 Tecno/紫光机型（973）。两条新条目更像路线需求：可选 host Vulkan 驱动与并行管线创建（1067）、Firefox 缺 WebGL/3D（1034）。

- 846 — [Graphics] Direct3D 9 fails to render (black screen) while Direct3D 11 GPU path has poor performance on Adreno 750（Adreno 750 上 D3D9 黑屏、D3D11 性能差）
- 405 — [GPU] Adreno 619: pipeline cannot be made (-13), Windows freezes after a D3D11 game and Bilibili（Adreno 619 管线创建失败（-13），跑完 D3D11 游戏后系统冻结）
- 1067 — GPU performance: parallel shader compilation & pipeline creation, GPU desktop composition, GPU clock in Task Manager, selectable host Vulkan driver (PanVK)（GPU 性能路线：并行着色器编译/管线创建、GPU 桌面合成、可选 host Vulkan 驱动（PanVK））
- 1034 — Firefox: 3D-графика / WebGL недоступна（Firefox 里 WebGL/3D 不可用）
- 932 — Project IGI (32-bit, DirectX 7) lags on Poco X3 Pro (Adreno 640)（32 位 Project IGI 在 Poco X3 Pro（Adreno 640）上卡顿）
- 782 — [Bug] pntgl (OpenGL 3.3): glBindBuffer on a deleted buffer name creates an empty buffer instead of GL_INVALID_OPERATION; no ARB_buffer_storage breaks WineD3D dynamic buffers（pntgl 的 glBindBuffer 语义错误，拖累 WineD3D 动态缓冲）

All numbers / 全部编号: 1067, 1036, 1035, 1034, 979, 973, 964, 959, 937, 932, 897, 887, 873, 846, 782, 724, 717, 707, 692, 627, 405, 238

### 4. Insufficient information / 信息不足 — 22

Doubled since the previous snapshot, from 10 to 22. Typical new titles: "ROHAM", "Trobles 2", "Error 137", "Lỗi tín hiệu 11", a bare issue link, or "反馈问题". Each needs one follow-up comment — version, device, steps, log — before it can be routed anywhere.

比上一份快照翻倍，从 10 条涨到 22 条。典型新标题：「ROHAM」「Trobles 2」「Error 137」「Lỗi tín hiệu 11」、只贴一个 issue 链接、或「反馈问题」。每条都要先追问一句——版本、机型、步骤、日志——才能分派。

- 1076 — ROHAM（标题只有「ROHAM」）
- 1074 — https://github.com/everettjf/PocketNT/issues/841（正文只有一个 issue 链接）
- 1055 — Trobles 2（标题只有「Trobles 2」）
- 1039 — Lỗi tín hiệu 11（标题只有「Lỗi tín hiệu 11」）
- 996 — Error 137（标题只有「Error 137」）
- 856 — gpu（标题只有「gpu」）

All numbers / 全部编号: 1076, 1074, 1055, 1049, 1039, 1027, 996, 915, 914, 856, 850, 808, 644, 575, 555, 433, 417, 399, 274, 202, 132, 44

### 5. 32-bit x86 and bitness errors / 32 位 x86 与位数不匹配 — 12

One family of failures wearing three masks: 0xc0000018 image-mapping conflict (878, 931), 0xc000007b bad image format (769), and managed BadImageFormatException (1046). Plus the usual 32-bit installers and legacy apps: JRE x32 (875), Wise Japanese app (872), Navicat (647), UltraViewer VB6 (909).

同一族故障的三种面具：0xc0000018 映像映射冲突（878、931）、0xc000007b 映像格式错误（769）、托管层 BadImageFormatException（1046）。另有常见 32 位安装器与老软件：JRE x32（875）、Wise 日文软件（872）、Navicat（647）、UltraViewer VB6（909）。

- 878 — 32-bit x86 program exits silently: NtMapViewOfSection returns 0xc0000018 -> 0xc0000145（32 位程序静默退出：NtMapViewOfSection 0xc0000018 → 0xc0000145）
- 931 — [Program] A packed game stops with "This file has been tampered with" (image mapping conflict, 0xc0000018)（加壳游戏报「文件已被篡改」（映像映射冲突 0xc0000018））
- 769 — [Device] vivo V2011A / Snapdragon 865 (Adreno 650): desktop runs, but 0xc000007b DLL load errors and focus-timeout exit（vivo V2011A 上 0xc000007b DLL 加载失败并因焦点超时退出）
- 1046 — BadImageFormatException (SlimDX / KeyInput) when launching RTCV / MultiHawk（启动 RTCV/MultiHawk 报 BadImageFormatException（SlimDX/KeyInput））
- 909 — UltraViewer 6.6.124 (x86, Visual Basic 6 + .NET) stops at start: "Error at Main: Out of memory"（UltraViewer（x86，VB6+.NET）启动即报内存不足）

All numbers / 全部编号: 1046, 931, 909, 878, 875, 872, 769, 722, 654, 647, 448, 427

### 6. Per-program crashes / 单个程序崩溃闪退 — 10

Crashes confined to one program while the desktop keeps running: Android Studio dying on Gradle sync (958), games exiting on first frame on Exynos 2100 / Mali-G78 (900), Blender 3.6 (695), and the odd one worth noting — the emulator exits when a cloud agent is handed control (1065).

只影响单个程序、桌面其余仍正常的崩溃：Android Studio 在 Gradle 同步时死（958）、Exynos 2100 / Mali-G78 上游戏首帧即退（900）、Blender 3.6（695），以及一条值得注意的——把控制权交给云端代理时模拟器直接退出（1065）。

- 1065 — When I hand over control to ChatGPT to complete some tasks for me, the emulator exits（把控制权交给云端代理执行任务时模拟器退出）
- 958 — Android Studio crashes during Gradle Import/Sync（Android Studio 在 Gradle 导入/同步时崩溃）
- 900 — PocketNT 0.5.2 – Games crash on launch and extremely poor performance (Exynos 2100 / Mali-G78)（Exynos 2100 / Mali-G78 上 0.5.2 游戏启动即崩、性能极差）
- 695 — Blender 3.6 LTS crashed（Blender 3.6 LTS 崩溃）

All numbers / 全部编号: 1065, 991, 958, 900, 695, 660, 614, 521, 455, 235

### 7. Startup, setup and installer failures / 启动、初始化与安装失败 — 9

Fewer than before, because several Kirin and Huawei reports were closed. What remains is sharp: pntshell/rundll32 dying with a setjmp checksum mismatch so the desktop never appears (941), Windows App Runtime failing at the licence step with 0xc0020036 (1053), Android 16 setup never finishing (889), Office MSI error 1410 (302).

数量比上次少，因为若干麒麟/华为报告已关闭。留下的都很锐利：pntshell/rundll32 因 setjmp 校验和不匹配而死导致桌面不出现（941）、Windows App Runtime 卡在许可证步骤 0xc0020036（1053）、Android 16 初始化走不完（889）、Office MSI 报 1410（302）。

- 941 — Windows desktop does not appear; pntshell/rundll32 die with a setjmp checksum mismatch（桌面不出现，pntshell/rundll32 因 setjmp 校验和不匹配而死）
- 1053 — Windows App Runtime 1.6 ARM64 installer fails at the license step (0xc0020036) on 0.5.6（安装器卡在许可证步骤 0xc0020036）
- 889 — Setup does not finish (OPPO PLT140, Android 16)（OPPO PLT140 / Android 16 上初始化走不完）
- 302 — LENOVO TB710FU: Office 2016 MSI VL fails with error 1410 (registry space), C2R exits silently（Office 2016 MSI 报 1410，C2R 静默退出）
- 6 — Blank blue screen on Redmi Note 9 Pro Max (Android 12), hard error 0xc0000145（红米 Note 9 Pro Max 上蓝屏 0xc0000145）

All numbers / 全部编号: 1053, 941, 893, 889, 617, 404, 302, 131, 6

### 8. Desktop, windows and shell UI / 桌面、窗口与外壳界面 — 7

Shell regressions and mismatches with native Windows: icons and wallpaper disappearing on 0.5.6 (1073), MetaTrader 5's menu bar staying white in dark mode although native Windows 11 is fine (1045), and the Linux build's hamburger menu not opening at all (1042).

外壳回归与和原生 Windows 的落差：0.5.6 上图标与壁纸消失（1073）、MT5 深色模式下菜单条发白而原生 Win11 正常（1045）、Linux 版汉堡菜单根本打不开（1042）。

- 1073 — Desktop icons and wallpaper disappear on 0.5.6 (OnePlus Pad OPD2407), fixed by downgrading to 0.3.3（0.5.6 上桌面图标与壁纸消失，降回 0.3.3 恢复）
- 1045 — MetaTrader 5 top menu bar remains white in dark mode on 0.5.6 (works on native Windows 11)（MT5 深色模式下顶部菜单条发白）
- 1042 — Linux: the menu (hamburger) does not open（Linux 版汉堡菜单打不开）
- 126 — The resource monitor doesn't work（资源监视器不工作）

All numbers / 全部编号: 1073, 1045, 1042, 607, 482, 176, 126

### 9. Input: touch, keyboard, mouse and gamepad / 输入：触控、键盘、鼠标与手柄 — 7

Touch is still delivered as mouse (698), external keyboards plus Gboard delete the wrong character on backspace (1058), and the on-screen gamepad still does nothing in some titles (971, 1017, 1069).

触摸仍当鼠标投递（698）、外接键盘配 Gboard 时退格删错字（1058）、屏幕手柄在部分游戏里依然没反应（971、1017、1069）。

- 698 — [Feature] Touches reach Windows programs as touches, not as a mouse（触摸按触摸事件送达，而不是一律当鼠标）
- 1058 — 外接键盘 + Gboard 拼音：未选字时按退格，删掉的是 Windows 里已输入的字
- 971 — The on-screen gamepad does nothing in some games (Resident Evil 7, Eterspire)（屏幕手柄在部分游戏里没反应）
- 1069 — Eternal Palace Sakura (demo): neither the mouse nor the gamepad does anything in the game（鼠标与手柄在该游戏里都无效）

All numbers / 全部编号: 1069, 1058, 1017, 971, 698, 678, 529

### 10. Network, shares and account sign-in / 网络、共享与账号登录 — 4

SMB shares cannot be mounted and the add/remove-programs dialog cannot add them either (1008), domain join fails at NetpMachineValidToJoin (788), Edge sign-in errors out (681).

SMB 共享挂不上，添加/删除程序里也加不了（1008）、域加入在 NetpMachineValidToJoin 失败（788）、Edge 登录报错（681）。

- 1008 — 不能访问smb共享，添加删除程序里面也没办法添加（SMB 共享不可用）
- 788 — Add-Computer: domain join fails at NetpMachineValidToJoin (empty SKU, unrecognized architecture, 0x1f)（域加入失败）
- 681 — Edge登录账号报错（Edge 登录报错）

All numbers / 全部编号: 1008, 788, 681, 230

### 11. System services and unimplemented kernel APIs / 系统服务与未实现的内核 API — 4

Small but load-bearing: NtCreateDebugObject (0xab) still missing (883), NetSetupSvc permanently disabled so third-party NDIS adapters cannot install (892), and named-pipe IPC access denied for BitDesk (1028) — the first IPC-level report in this bucket.

数量少但关键：NtCreateDebugObject（0xab）仍未实现（883）、NetSetupSvc 被永久禁用导致第三方 NDIS 网卡装不上（892）、BitDesk 的命名管道 IPC 被拒（1028）——这是该类里第一条 IPC 层面的报告。

- 883 — `NtCreateDebugObject (0xab)` not implemented, breaking an Argus Task Manager replacement（未实现，Argus 替代品起不来）
- 892 — NetSetupSvc is permanently disabled: third-party NDIS virtual network adapters cannot be installed（第三方 NDIS 网卡装不上）
- 1028 — BitDesk reports offline despite successful server connectivity — Named Pipe IPC access denied（命名管道 IPC 拒绝访问）

All numbers / 全部编号: 1028, 892, 883, 502

### 12. Performance and resource use / 性能与资源占用 — 2

General lag and freezing (975) and the standing 8 GB-and-below memory/CPU request (517). Several GPU issues also carry a performance component.

整体卡顿与冻结（975），以及长期挂着的 8GB 及以下省内存/CPU 请求（517）。另有多条 GPU issue 同时带性能成分。

- 975 — System lagging and freezing issues（系统整体卡顿、冻结）
- 517 — Use less memory and processor time, above all on devices with 8 GB or less（8GB 及以下机型的内存与 CPU 占用优化）

All numbers / 全部编号: 975, 517

### 13. Whole-device freeze, reboot and process kill / 整机冻结、重启与进程被杀 — 2

Metaphor: ReFantazio reboots the phone (966); a Huawei Changxiang 70X freezes and reboots after restarting PocketNT (409). Two reports, worst impact.

《暗喻幻想》直接把手机重启（966）；华为畅享 70X 关机再启动 PocketNT 后冻结并重启整机（409）。两条，伤害最大。

- 966 — Metaphor: ReFantazio reboots the phone（《暗喻幻想》运行中把手机重启）
- 409 — Freeze and phone reboot after shutting down and starting PocketNT again (Huawei Changxiang 70X, 0.2.9)（关机再启动后冻结并重启整机）

All numbers / 全部编号: 966, 409

## Closed since the previous snapshot / 上次快照后已关闭

Ten issues that were open on 2026-12-31 no longer appear in the open list: 895 (icons blank after a scaling change), 885 and 874 and 737 (virtual gamepad requests), 827 (Neverwinter Nights 2), 784 (EQuake), 682 (PocketNT exits when screen sharing), 673 (HarmonyOS cannot enter Windows), 488 (PARANORMASIGHT), 471 (Huawei MRO-W00 desktop never appears).

2026-12-31 快照里还开着、现在已不在 open 列表里的有 10 条：895（改缩放后图标空白）、885 与 874 与 737（虚拟手柄相关诉求）、827（无冬之夜 2）、784（EQuake）、682（共享屏幕时退出）、673（鸿蒙进不去）、488（PARANORMASIGHT）、471（华为 MRO-W00 桌面不出现）。

## Observations / 观察

- **Inflow is the story, not the backlog.** 74 new issues in 24 hours against 10 closed. Triage capacity, not bug count, is the constraint.
- **Insufficient-information reports doubled** to 22. Most new titles carry one clause and no version, device or log.
- **The 32-bit family is still one bug in three costumes** — 0xc0000018, 0xc000007b, BadImageFormatException. A single fix would close roughly a tenth of the open list.
- **0.5.6 owns the regressions.** 21 of 105 version-tagged issues are filed against it, ahead of 0.5.2 (12) and 0.3.1 (10).
- **Two GPU entries are roadmap asks**, not bugs: selectable host Vulkan driver with parallel pipeline creation (1067), and OpenGL/WGL for Minecraft (1024).

- **真正的新闻是涌入量，不是积压。** 24 小时新增 74 条、关闭 10 条。瓶颈是分诊人力，不是 bug 总量。
- **信息不足翻倍到 22 条。** 新标题大多一句话，没有版本、机型、日志。
- **32 位那一族仍是同一个 bug 的三副面孔** —— 0xc0000018、0xc000007b、BadImageFormatException。修一次大约能关掉一成未关闭清单。
- **回归主要挂在 0.5.6 上。** 105 条带版本标签里 21 条指向它，高于 0.5.2 的 12 条与 0.3.1 的 10 条。
- **两条 GPU 条目其实是路线诉求**：可选 host Vulkan 驱动并并行建管线（1067）、Minecraft 要的 OpenGL/WGL（1024）。

## Method / 统计口径

- Source: `list_issues`, `everettjf/PocketNT`, `state=OPEN`, 100 per page, two pages; `totalCount` 169, `hasNextPage=false` on page 2.
- Each number appears exactly once across the 13 themes; the generating script asserts this, plus the 169 total, before writing the file.
- Titles are copied from the API. Where a report's title was an unedited bug-template dump, it is shown normalised and marked as such; parenthetical notes are this digest's, not the reporter's.

- 数据来源：`list_issues`，`everettjf/PocketNT`，`state=OPEN`，每页 100 条、共两页；`totalCount` 169，第二页 `hasNextPage=false`。
- 每个编号在 13 个主题里各出现且仅一次；生成脚本在写文件前断言这一点以及 169 的总数。
- 标题取自 API 原文；个别报告标题只是未填写的 bug 模板，做规整后会标注；括号内的注解由本汇总添加，不是报告者原文。
