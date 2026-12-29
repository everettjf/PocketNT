# PocketNT 代码地图（简体中文）

> 据 `everettjf/PocketNT` 主分支源码与 `docs/architecture.md` 整理，对应 `0.2.5`（versionCode 30）。
> 一句话：**PocketNT 不是模拟器**——它不翻译指令、不跑完整 NT 内核镜像，而是自己写了一个“用户态 NT 内核”（`pocketnt`），让真正的 Windows 程序（ARM64 原生 / x64 用系统自带 Prism / x86 走 WOW64）在 Android 上以普通 Linux 进程的形态跑起来。

## 1. 仓库骨架

```
PocketNT/
├── kernel/     ~5.0 万行 C++  用户态 NT 内核（产出 libpocketnt.so）
├── driver/     ~1.35 万行     给 Windows 用的“驱动”：显卡/声音/Vulkan，编成 Windows DLL
├── shell/      ~0.48 万行     自研 Windows 桌面 pntshell.exe
├── setup/      ~0.19 万行     pntsetup：解 WIM/ISO 建 rootfs（LZX/LZMS、UDF、ISO9660）
├── app/        33 个 Java 类   Android 外壳（无 Gradle，aapt2+javac+d8）
├── scripts/    构建与校验脚本
├── tests/      设备上的行为测试
├── docs/       架构、开发、安装、程序兼容、路线图
└── site/       官网静态页
```

```
kernel/  --CMake + NDK-->  pocketnt, pntgpu, pntsound, pntsetup  （Android ELF）
driver/  --Zig-->          pntd3d.dll / pntaudio.dll / pntvk.dll ×3 架构
shell/   --Zig-->          pntshell.exe                          （Windows PE）
app/     --aapt2+d8-->     PocketNT.apk
```

## 2. 运行时全景

```
Android App (Java)
  └─ Session（前台服务保活，起 kernel）
       └─ pocketnt --session …            ← 用户态 NT 内核（libpocketnt.so）
            ├─ 每个 Windows 进程 = 一个 Linux 进程，各跑一份 pocketnt
            ├─ session 共享内存：窗口、GDI 对象、注册表改动、跨进程内核对象
            ├─ zygote（spawn.hpp）：启动时 fork 出的干净副本，之后按 BootSpec 再 fork
            ├─ pntgpu（Android 程序）← D3D11 → pntd3d.dll → 环形缓冲 → Vulkan
            ├─ pntsound（Android 程序）← pntaudio.dll → AAudio
            └─ pntshell.exe（Windows 程序）= 桌面本身
```

## 3. 核心机制

### 3.1 系统调用怎么被接管

- Windows ARM64 用 `svc #0` 进内核，服务号在 `x8`。
- `kernel/src/trap.cpp` 装 seccomp 过滤器：内核自己（含 libc）的 `svc` 放行，其余 `svc` 一律触发 `SIGSYS`。
- SIGSYS handler 保存 Windows 寄存器、切 `x18`（Windows 把 TEB 放这里）、按号分发。
- 服务号**不写死**：启动时 `bind_syscalls`（`syscall.hpp`）读 `ntdll` 里每个 `Nt*` stub 的 `svc` 立即数，按名字绑定到 `NTSYS(NtXxx)` 的处理函数；`win32u` 同理。没实现的调用会连参数一起打日志。
- `kernel/src/enter.S` 的 `pn_enter()`：把 Windows 寄存器上下文装回 CPU 再 `br x17` 跳进去（x16/x17 在 Windows ABI 里是 scratch）。
- `oldcpu.cpp`：ARMv8.0 没有 v8.1 原子指令，生成共享镜像时换成跳转桩，用 load/store-exclusive 模拟。

### 3.2 进程与内存

- `vm.hpp / vm.cpp`：`AddressSpace` 维护“Windows 眼中的地址空间”，再映射到宿主。
- `image.cpp`：`C:\Windows`、`C:\Program Files` 里的 PE 不能直接 mmap（段对齐不是页对齐），于是在 root 旁生成 `rootfs.images` 副本，按内存布局排好并固定到统一基址——DLL 代码页全机只驻留一份。
- ARM64X 双视图 DLL、ARM64EC 代码位图（`EcCodeBitMap`）、x64 内存序、WOW64 的 32 位布局（`g_wow`）都在这一层。

### 3.3 进程创建

- `spawn.hpp`：会话启动时 fork 一个 zygote（在任何线程和 seccomp 之前），之后要新进程就 fork 它再跑一份新内核；父进程用 `BootSpec` + 控制 socket 传继承句柄的 fd，走 ready / resume / exit 三段握手。
- `boot.cpp`：映射 `ntdll` 与程序本体，搭 PEB、首线程 TEB、KUSER_SHARED_DATA、进程参数、API set schema、NLS 表，然后跳 `LdrInitializeThunk`。

### 3.4 NT 子系统（`kernel/src/nt/`，54 个文件）

| 领域 | 文件 |
| --- | --- |
| 虚拟内存/段/镜像 | `nt/vm.cpp`、`vm.cpp`、`image.cpp` |
| 对象、句柄、命名空间 | `object.cpp` |
| 文件系统（C:=root，Z:=宿主 `/`，其余靠 `--drive`） | `fs.cpp`、`nt/file.cpp` |
| 注册表（hive 原地读，改动写 journal） | `registry.cpp`、`nt/registry.cpp` |
| 同步对象与等待 | `object.cpp`、`nt/sync.cpp` |
| 目录变更通知 | `nt/notify.cpp` |
| IOCP、命名管道 | `nt/iocp.cpp`、`nt/pipe.cpp` |
| 进程/线程 | `nt/process.cpp`、`nt/spawn.cpp` |
| 控制台 | `console.cpp`、`nt/condrv.cpp` |
| CSRSS | `nt/csr.cpp` |
| ALPC | `nt/alpc.cpp` |
| 网络 | `nt/afd.cpp`、`nt/nsi.cpp`、`nt/dns.cpp`、`nt/icmp.cpp` |
| 令牌与安全 | `nt/token.cpp`、`nt/ksec.cpp` |
| 声音、MMCSS | `nt/sound.cpp`、`nt/mmcss.cpp` |
| 用户账户 | `nt/accounts.cpp` |
| 时区 | `timezone.cpp` |
| WNF、文件锁、挂载 | `nt/wnf.cpp`、`nt/lock.cpp`、`nt/mount.cpp` |
| 光盘 | `nt/iso9660.cpp`、`nt/udf.cpp`、`nt/usb_optical.cpp`、`nt/disc.cpp` |

### 3.5 win32k（`kernel/src/win32k/`）

`user32`/`gdi32`/`win32u` 期待的内核半边：`shared.cpp`（SHAREDINFO、桌面堆）、`window.cpp`/`class.cpp`/`message.cpp`/`defwnd.cpp`（用户态回调 + `NtCallbackReturn`）、`hook.cpp`/`events.cpp`、`paint.cpp`/`dc.cpp`/`gdi.cpp`、`host.cpp`（会话宿主，合成画面与收输入）、`view.cpp`（独立视图）、`font.cpp`（自写 TrueType + 扫描线）、`input.cpp`/`sysparams.cpp`/`drawncaret.cpp`。

### 3.6 图形栈

```
程序 → d3d11.dll → pntd3d.dll (driver/umd) ─环形缓冲+共享显存─► pntgpu (driver/gpu) → 手机 Vulkan
       微软的     我们的 UMD                            Android 程序
```

`pntgpu` 必须是独立 Android 程序（Vulkan 驱动要 bionic libc）。显存按四种方案依次试：Vulkan 导出（PowerVR/Adreno）→ 不告知的 buffer（Xclipse）→ dma-buf → Linux 分配（`/dev/dma_heap`、`/dev/ion`）再 import（Mali）。DXBC（SM4/5）一次性翻 SPIR-V（`dxbc.cpp`）。D3D12/9 走 WARP。

### 3.7 shell

`pntshell.exe` 用公开接口：`start.cpp`/`programs.cpp`（开始菜单）、`taskbar.cpp`、`switcher.cpp`（实时缩略图）、`tray.cpp`、`wallpaper.cpp`、`files.cpp`、`viewer.cpp`、`logon.cpp`（建 `user` 管理员并登录）、`native.cpp`（空闲时 `ngen.exe` 预编译 .NET）。

### 3.8 App 层

`Kernel.java`（子进程跑 `libpocketnt.so`，rootfs 在 `filesDir/rootfs`，支持导入 `rootfs.tar`）、`Session.java`/`SessionService.java`（前台保活）、`MainActivity`/`ProgramActivity`/`PanelView`/`Link`（共享内存收帧、发输入）、`Setup.java`/`WindowsImage.java`/`Download.java`（下载校验镜像交给 `pntsetup`）、`Gpu.java`（先跑 `pntgpu --probe`，失败就 `POCKETNT_GPU=0`）。

### 3.9 内核命令行

`--root`、`--drive D=/sdcard=Phone`（把手机目录挂成盘符）、`--iso`、`--cwd`、`--session`、`--acp`、`--log`、`--system`、`--console`/`--no-console`、`--child`、`-v/-vv/-vvv`。

## 4. 二次开发入口

| 目标 | 起点 |
| --- | --- |
| 加 `Nt*` 调用 | `kernel/src/nt/*.cpp` 用 `NTSYS(NtXxx)`；先 `-vv` 看未处理调用日志 |
| 修程序崩溃 | `--log` + `-vvv`，看 seccomp 分发、`BootSpec`、ARM64X/EC |
| 盘符/手机目录 | 已支持 `--drive`，要做 UI 就改 `Session.java` |
| 桌面外观 | `shell/`、`wallpaper.cpp`、`theme.cpp` |
| 图形特性 | `driver/umd` + `driver/gpu/server.cpp` |
| 新镜像格式 | `setup/`（WIM/LZX/LZMS 已在） |

## 5. 硬约束

arm64、Android 10 以上、约 14GB 空间、合法 Windows 11 ARM64 授权、免 root、GPL-3.0。
