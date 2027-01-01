import { common } from '@kit.AbilityKit';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { pasteboard, systemDateTime } from '@kit.BasicServicesKit';
import { KeyboardAvoidMode, LengthMetrics, promptAction, window } from '@kit.ArkUI';
import { displaySync } from '@kit.ArkGraphics2D';
import nt from 'libpnt_ohos.so';
import { DesktopClipboard, hasClipboardReadDeclaration, loadClipboardSync } from '../desktop/DesktopClipboard';
import { DesktopIme } from '../desktop/DesktopIme';
import { DesktopInput } from '../desktop/DesktopInput';
import { DesktopPower } from '../desktop/DesktopPower';
import { DesktopTools } from '../desktop/DesktopTools';
import { GraphicsMode, graphicsPreference, hasWow64, installGraphicsDrivers, installSystemComponents,
  resolveGraphics, saveGraphicsSetting } from '../windows/GuestComponents';
import { ImageDownloadState, WindowsDownload } from '../windows/WindowsDownload';
import { defaultWindowsImage, WINDOWS_IMAGES, WINDOWS_VERSION, WindowsImage } from '../windows/WindowsCatalog';
import { appDownload } from '../windows/WindowsFiles';
import { professionalEdition } from '../windows/WindowsImages';

const DESKTOP_FOCUS: string = 'windows-desktop';
const CURSOR_SIZE: number = 15;
const STARTUP_TIMEOUT_MS: number = 45_000;
const SHUTDOWN_RETRY_MS: number = 10_000;
const WINDOWS_TERMS: string = 'https://www.microsoft.com/useterms';
enum DownloadAction {
  Restore, Refresh, Start, Pause, Discard
}

class DesktopSurface extends XComponentController {
  private currentId: string = '';
  private pendingRect?: SurfaceRect;
  private resize: () => void;

  constructor(resize: () => void) {
    super();
    this.resize = resize;
  }

  onSurfaceCreated(id: string): void {
    this.currentId = id;
    this.pendingRect = undefined;
    nt.setSurface(id);
    this.resize();
  }

  onSurfaceChanged(id: string, rect: SurfaceRect): void {
    // A move between displays can change physical pixels without changing layout in VP.
    if (id !== this.currentId || rect.surfaceWidth <= 0 || rect.surfaceHeight <= 0) return;
    this.pendingRect = rect;
    this.resize();
  }

  onSurfaceDestroyed(id: string): void {
    if (id !== this.currentId) return;
    this.currentId = '';
    this.pendingRect = undefined;
    nt.setSurface('');
  }

  resizeDesktop(fallbackWidth: number, fallbackHeight: number): void {
    if (!this.currentId) return;
    let rect = this.pendingRect;
    this.pendingRect = undefined;
    try {
      // The page may become visible again after the surface reached its final size.
      const current = this.getXComponentSurfaceRect();
      if (current.surfaceWidth > 0 && current.surfaceHeight > 0) rect = current;
    } catch (_) {}
    if (rect && rect.surfaceWidth > 0 && rect.surfaceHeight > 0) {
      nt.resizeDesktop(Math.round(rect.surfaceWidth), Math.round(rect.surfaceHeight));
    } else {
      nt.resizeDesktop(fallbackWidth, fallbackHeight);
    }
  }
}

@Entry
@Component
struct Index {
  @State private ready: boolean = false;
  @State private mode: number = 0;
  @State private busy: boolean = false;
  @State private opening: boolean = false;
  @State private inspecting: boolean = false;
  @State private graphicsRecovery: boolean = false;
  @State private showImageDownload: boolean = false;
  @State private imageDownloadBusy: boolean = false;
  @State private imageDownloadState: ImageDownloadState = ImageDownloadState.Idle;
  @State private imageDownloadBytes: number = 0;
  @State private imageDownloadStatus: string = '';
  @State private windowsLanguage: number = defaultWindowsImage();
  @State private acceptedTerms: boolean = false;
  @State private setupAgain: boolean = false;
  private imageDownload?: WindowsDownload;
  private imageDownloadTimer: number = -1;
  private imageUri: string = '';
  private startupDeadline: number = 0;
  @State private status: string = '';
  @State private installPercent: number = -1;
  @State private touchpadMode: boolean = false;
  @State private cursorVisible: boolean = false;
  @State private cursorX: number = 0;
  @State private cursorY: number = 0;
  @State private shutdownRecovery: boolean = false;
  private shutdownTimer: number = -1;
  private shutdownPrompt: boolean = false;
  @State private fullscreen: boolean = false;
  @State private desktopToolsOpen: boolean = false;
  private clipboardBusy: boolean = false;
  @State private clipboardSync: boolean = true;
  @State private clipboardReadAllowed: boolean = false;
  @State private clipboardPasteAvailable: boolean = false;
  @State private clipboardPermissionAvailable: boolean = false;
  @State private hardwareGraphics: boolean = false;
  @State private drawWidth: number = 1;
  @State private drawHeight: number = 1;
  private resizeTimer: number = -1;
  private restoreWindow: boolean = false;
  private home: string = '';
  private downloadFolder: Promise<string> = Promise.resolve('');
  private importRoot: string = '';
  private installTotal: number = 0;
  private nextInstallUpdate: number = 0;
  private timer: number = -1;
  private desktopFrames?: displaySync.DisplaySync;
  private desktopFramesRunning: boolean = false;
  private desktopIdleFrames: number = 0;
  private windowChange: Promise<void> = Promise.resolve();
  private autoDesktop: boolean = false;
  private desktopInput: DesktopInput = new DesktopInput(() => this.focusDesktop(),
    () => void this.pasteAfterAuthorization(), (x: number, y: number, visible: boolean) => {
      this.cursorVisible = visible;
      if (visible) {
        this.cursorX = x;
        this.cursorY = y;
      }
    });
  private controller: DesktopSurface = new DesktopSurface(() => this.scheduleDesktopResize());
  private ime: DesktopIme = new DesktopIme();
  private desktopPower: DesktopPower = new DesktopPower();
  private desktopFocused: boolean = false;
  private desktopFocusRequested: boolean = false;
  private pageVisible: boolean = true;
  private clipboardRequestEpoch: number = 0;
  private clipboard: DesktopClipboard = new DesktopClipboard((allowed: boolean) => this.clipboardReadAllowed = allowed,
    (available: boolean) => this.clipboardPasteAvailable = available);

  private context(): common.UIAbilityContext {
    return this.getUIContext().getHostContext() as common.UIAbilityContext;
  }

  aboutToAppear(): void {
    this.home = this.context().filesDir + '/pocketnt';
    try {
      if (!this.exists(this.home)) {
        fs.mkdirSync(this.home, true);
      }
      this.importRoot = nt.root(this.home);
      this.ready = this.hasWindows();
      this.selectLanguage(this.windowsLanguage);
      this.imageDownloadTimer = setInterval(() => {
        if (this.pageVisible && this.showImageDownload && this.downloadInProgress()) {
          void this.updateImageDownload(DownloadAction.Refresh);
        }
      }, 1500);
      this.hardwareGraphics = graphicsPreference(this.home) !== GraphicsMode.Off;
      this.downloadFolder = appDownload(this.context()).catch(() => '');
      void loadClipboardSync(this.context()).then((enabled: boolean) => this.clipboardSync = enabled).catch(() => {});
      void hasClipboardReadDeclaration().then((available: boolean) => this.clipboardPermissionAvailable = available)
        .catch(() => {});
      nt.onFrameAvailable(() => this.requestDesktopFrame());
      this.timer = setInterval(() => this.tick(), 33);
      if (this.ready) void this.start();
    } catch (error) {
      this.status = '应用目录不可用';
    }
  }

  aboutToDisappear(): void {
    clearInterval(this.timer);
    clearInterval(this.imageDownloadTimer);
    clearTimeout(this.resizeTimer);
    clearTimeout(this.shutdownTimer);
    nt.setDesktopVisible(false);
    this.stopDesktopFrames();
    this.desktopFrames?.off('frame');
    this.desktopFrames = undefined;
    nt.onFrameAvailable();
    this.ime.sync('', this.getUIContext());
    this.clipboard.setActive(false);
    this.desktopInput.release();
    this.desktopInput.gamepads.session(false);
    this.desktopPower.session(false);
    nt.stop();
  }

  onPageHide(): void {
    clearTimeout(this.resizeTimer);
    this.pageVisible = false;
    nt.setDesktopVisible(false);
    this.stopDesktopFrames();
    this.clipboardRequestEpoch++;
    this.clipboard.setActive(false);
    this.ime.sync('', this.getUIContext());
    this.desktopInput.release();
  }

  onPageShow(): void {
    this.pageVisible = true;
    this.scheduleDesktopResize();
    void this.desktopInput.gamepads.refresh();
    this.desktopPower.refresh();
    if (this.opening && this.startupDeadline) this.startupDeadline = Date.now() + STARTUP_TIMEOUT_MS;
    nt.setDesktopVisible(this.fullscreen || this.opening);
    if (this.fullscreen) this.focusDesktop();
  }

  private requestDesktopFrame(): void {
    if ((!this.fullscreen && !this.opening) || !this.pageVisible || this.desktopFramesRunning) return;
    this.getUIContext().runScopedTask(() => {
      if (!this.desktopFrames) {
        const frames = displaySync.create();
        frames.setExpectedFrameRateRange({ min: 0, max: 60, expected: 60 });
        frames.on('frame', () => {
          if (!this.desktopFramesRunning) return;
          this.desktopIdleFrames = nt.presentFrame() ? 0 : this.desktopIdleFrames + 1;
          if (this.desktopIdleFrames >= 2) this.stopDesktopFrames();
        });
        this.desktopFrames = frames;
      }
      this.desktopIdleFrames = 0;
      this.desktopFrames.start();
      this.desktopFramesRunning = true;
    });
  }

  private stopDesktopFrames(): void {
    if (!this.desktopFramesRunning) return;
    this.desktopFramesRunning = false;
    this.desktopFrames?.stop();
  }

  onBackPress(): boolean {
    if (this.fullscreen) {
      this.setDesktopToolsOpen(!this.desktopToolsOpen);
      return true;
    }
    return false;
  }

  private exists(path: string): boolean {
    try {
      return fs.accessSync(path);
    } catch (error) {
      return false;
    }
  }

  private hasWindows(): boolean {
    return this.exists(nt.root(this.home) + '/Windows/System32/ntdll.dll');
  }

  private tick(): void {
    const state = nt.poll();
    this.desktopPower.session(state === 1 || state === 2);
    // Keep the same controller slots while reconnecting to a running session.
    if (state !== 1) this.desktopInput.gamepads.session(state === 2);
    if (state === 2 && this.desktopFocusRequested && this.fullscreen && this.pageVisible && !this.shutdownPrompt) {
      try {
        this.getUIContext().getFocusController().requestFocus(DESKTOP_FOCUS);
        this.desktopFocusRequested = false;
      } catch (error) {
        // The next layout pass can run after the window enters immersive mode.
      }
    }
    this.clipboard.setActive(this.clipboardSync && state === 2 && this.fullscreen && this.pageVisible);
    if (!this.clipboardBusy) this.clipboard.poll();
    if (state === 2 && this.fullscreen && this.pageVisible && this.desktopFocused &&
      !this.shutdownPrompt) {
      this.ime.sync(nt.textFocus(), this.getUIContext());
    } else {
      this.ime.sync('', this.getUIContext());
    }
    if (state === 3 && !this.inspecting && Date.now() >= this.nextInstallUpdate) {
      this.nextInstallUpdate = Date.now() + 750;
      void this.updateInstallProgress();
    }
    if (this.mode !== state) {
      const previous = this.mode;
      this.mode = state;
      if (state === 0 && previous === 3) {
        if (this.inspecting) {
          void this.finishImageInspection();
        } else {
          this.ready = this.hasWindows();
          if (this.ready && nt.root(this.home) !== this.importRoot) {
            this.status = '';
            this.setupAgain = false;
            void this.start();
          } else {
            this.status = 'Windows could not be installed';
          }
        }
      } else if (state === 0 && previous !== 0) {
        this.clipboardRequestEpoch++;
        this.clipboard.resetSession();
        if (this.opening) {
          this.finishStartupFailure('Windows 未能启动，请重试');
        } else if (this.fullscreen) {
          this.arrangeWindow(false);
        }
      }
    }
    if (!this.opening || !this.startupDeadline || !this.pageVisible) return;
    if (state === 2 && nt.desktopReady()) {
      this.opening = false;
      this.startupDeadline = 0;
      this.autoDesktop = false;
      this.status = '';
      this.arrangeWindow(true);
    } else if (state === 2 && this.autoDesktop) {
      this.autoDesktop = false;
      if (!nt.launch('pntshell.exe')) {
        this.finishStartupFailure('无法打开 Windows 桌面，请重试');
      }
    } else if (Date.now() >= this.startupDeadline) {
      this.finishStartupFailure('Windows 桌面未能就绪，请重试');
    }
  }

  private finishStartupFailure(message: string): void {
    this.opening = false;
    this.startupDeadline = 0;
    this.autoDesktop = false;
    this.graphicsRecovery = this.hardwareGraphics;
    this.status = message;
    nt.setDesktopVisible(false);
    this.stopDesktopFrames();
    if (this.mode !== 0) nt.stop();
  }

  private async updateInstallProgress(): Promise<void> {
    const path = this.home + '/install.log';
    try {
      if (this.installTotal === 0) {
        const head = await fs.readText(path, { offset: 0, length: 128 });
        const total = head.match(/^total (\d+)\n/m);
        if (total) {
          this.installTotal = Number(total[1]);
        }
      }
      if (this.installTotal > 0) {
        const stats = await fs.stat(path);
        const tail = await fs.readText(path, { offset: Math.max(0, stats.size - 512), length: 512 });
        const lines = tail.match(/^done \d+$/gm);
        if (lines && this.mode === 3) {
          const extracted = Number(lines[lines.length - 1].slice(5));
          this.installPercent = Math.min(100, Math.floor(100 * extracted / this.installTotal));
          this.status = 'Installing Windows';
        }
      }
    } catch (error) {
      // The installer may still be opening or writing the progress log.
    }
  }

  private async choose(): Promise<string> {
    const options = new picker.DocumentSelectOptions();
    options.maxSelectNumber = 1;
    const files = await new picker.DocumentViewPicker(this.context()).select(options);
    return files.length ? files[0] : '';
  }

  private selectedImage(): WindowsImage {
    return WINDOWS_IMAGES[this.windowsLanguage];
  }

  private selectLanguage(index: number): void {
    if (this.busy || this.imageDownloadBusy || this.showImageDownload) return;
    this.windowsLanguage = index;
    this.imageDownload = new WindowsDownload(this.context(), this.home, this.selectedImage());
    this.imageDownloadState = ImageDownloadState.Idle;
    void this.updateImageDownload(DownloadAction.Restore);
  }

  private async selectImage(): Promise<void> {
    if (this.busy || this.opening || this.mode !== 0 || !this.acceptedTerms) return;
    this.busy = true;
    try {
      const uri = await this.choose();
      if (!uri) return;
      if (!await this.checkSelectedImage(uri)) {
        this.status = 'Choose a supported Windows 11 ARM64 installation image';
        return;
      }
      await this.inspectImage(uri);
    } catch (_) {
      this.status = 'The installation image could not be read';
    } finally {
      this.busy = false;
    }
  }

  private async checkSelectedImage(uri: string): Promise<boolean> {
    const file = await fs.open(uri, fs.OpenMode.READ_ONLY);
    try {
      const size = (await fs.stat(file.fd)).size;
      const image = WINDOWS_IMAGES.find((item: WindowsImage) => item.size === size);
      if (image) {
        this.status = 'Checking the installation image';
        const digest = cryptoFramework.createMd('SHA256');
        const buffer = new ArrayBuffer(4 * 1024 * 1024);
        let remaining = size;
        while (remaining > 0) {
          const count = await fs.read(file.fd, buffer, { length: Math.min(buffer.byteLength, remaining) });
          if (!count) return false;
          await digest.update({ data: new Uint8Array(buffer, 0, count) });
          remaining -= count;
        }
        const result = await digest.digest();
        return Array.from(result.data).map((byte: number) => byte.toString(16).padStart(2, '0')).join('') === image.sha256;
      }
      const marker = new ArrayBuffer(5);
      if (await fs.read(file.fd, marker, { offset: 32769 }) !== marker.byteLength) return false;
      const tag = Array.from(new Uint8Array(marker)).map((byte: number) => String.fromCharCode(byte)).join('');
      return ['CD001', 'BEA01', 'NSR02', 'NSR03'].includes(tag);
    } finally {
      await fs.close(file);
    }
  }

  private async inspectImage(path: string): Promise<void> {
    this.showImageDownload = false;
    this.imageUri = path;
    this.status = '';
    const log = this.home + '/image-editions.log';
    if (this.exists(log)) await fs.unlink(log);
    const image = await fs.open(path, fs.OpenMode.READ_ONLY);
    try {
      const error = nt.inspectImage(image.fd, this.home);
      if (error) {
        this.imageUri = '';
        this.status = error;
      } else {
        this.inspecting = true;
        this.mode = 3;
      }
    } finally {
      await fs.close(image);
    }
  }

  private downloadInProgress(): boolean {
    return this.imageDownloadState === ImageDownloadState.Waiting ||
      this.imageDownloadState === ImageDownloadState.Downloading;
  }

  private async updateImageDownload(action: DownloadAction): Promise<void> {
    const download = this.imageDownload;
    if (!download || this.imageDownloadBusy) return;
    this.imageDownloadBusy = true;
    this.imageDownloadStatus = '';
    try {
      if (action === DownloadAction.Restore) await download.restore();
      if (action === DownloadAction.Start && !await download.start()) {
        this.imageDownloadStatus = '存储空间不足，请释放空间后重试';
      }
      if (action === DownloadAction.Pause) await download.pause();
      if (action === DownloadAction.Discard) await download.discard();
      let progress = await download.progress();
      this.imageDownloadState = progress.state;
      this.imageDownloadBytes = progress.bytes;
      if (progress.state === ImageDownloadState.Checking && this.showImageDownload) {
        progress = await download.verify();
        this.imageDownloadState = progress.state;
        this.imageDownloadBytes = progress.bytes;
      }
    } catch (error) {
      this.imageDownloadStatus = '无法完成下载操作，请重试';
      this.imageDownloadState = ImageDownloadState.Interrupted;
    } finally {
      this.imageDownloadBusy = false;
    }
    if (this.showImageDownload && this.imageDownloadState === ImageDownloadState.Ready) {
      await this.inspectDownloadedImage();
    }
  }

  private openImageDownload(): void {
    if (!this.workspaceAvailable() || this.imageDownloadBusy || !this.acceptedTerms) return;
    this.status = '';
    this.showImageDownload = true;
    const shouldStart = this.imageDownloadState === ImageDownloadState.Idle;
    void this.updateImageDownload(shouldStart ? DownloadAction.Start : DownloadAction.Refresh);
  }

  private async inspectDownloadedImage(): Promise<void> {
    const download = this.imageDownload;
    if (!download || !this.workspaceAvailable() || this.imageDownloadBusy || !this.acceptedTerms ||
      this.imageDownloadState !== ImageDownloadState.Ready) return;
    this.busy = true;
    try {
      await this.inspectImage(download.image);
    } catch (error) {
      this.imageUri = '';
      this.status = '无法读取下载的镜像，请重新下载';
    } finally {
      this.busy = false;
    }
  }

  private async discardImageDownload(): Promise<void> {
    const cached = this.imageDownloadState === ImageDownloadState.Ready;
    const answer = await this.getUIContext().getPromptAction().showDialog({
      title: cached ? '删除安装镜像？' : '取消下载？',
      message: cached ? '删除后可以重新下载 Windows 安装镜像。' : '已下载的部分将被删除。',
      buttons: [{ text: '返回', color: '#455E74' }, { text: '删除', color: '#9D302F' }]
    });
    if (answer.index !== 1) return;
    await this.updateImageDownload(DownloadAction.Discard);
    if (this.imageDownloadState === ImageDownloadState.Idle) this.showImageDownload = false;
  }

  private async finishImageInspection(): Promise<void> {
    this.busy = true;
    const log = await fs.readText(this.home + '/image-editions.log', { length: 128 * 1024 }).catch(() => '');
    const edition = professionalEdition(log);
    this.inspecting = false;
    this.busy = false;
    if (!edition) {
      this.imageUri = '';
      this.status = 'The image does not contain Windows 11 Pro for ARM64';
      return;
    }
    await this.installImage(edition);
  }

  private async installImage(edition: string): Promise<void> {
    if (!this.imageUri || this.busy || this.mode !== 0 || !this.acceptedTerms) return;
    this.busy = true;
    try {
      if (this.ready) {
        const answer = await this.getUIContext().getPromptAction().showDialog({
          title: 'Install Windows again?',
          message: 'This replaces the Windows C: drive, including its installed programs and settings. Copy files you want to keep first.',
          buttons: [{ text: 'Cancel', color: '#455E74' }, { text: 'Install again', color: '#9D302F' }]
        }).catch(() => undefined);
        if (answer?.index !== 1) return;
      }
      const image = await fs.open(this.imageUri, fs.OpenMode.READ_ONLY);
      try {
        this.importRoot = nt.root(this.home);
        const error = nt.install(image.fd, this.home, edition, false, this.ready);
        if (error) {
          this.status = error;
        } else {
          this.installTotal = 0;
          this.installPercent = -1;
          this.nextInstallUpdate = Date.now() + 750;
          this.mode = 3;
          this.status = 'Preparing to install Windows';
        }
      } finally {
        await fs.close(image);
      }
    } catch (_) {
      this.status = 'The installation image could not be opened';
    } finally {
      this.imageUri = '';
      this.busy = false;
    }
  }

  private async setHardwareGraphics(enabled: boolean): Promise<void> {
    if (this.busy || this.mode !== 0 || this.hardwareGraphics === enabled) {
      return;
    }
    this.busy = true;
    const previous = this.hardwareGraphics;
    this.hardwareGraphics = enabled;
    try {
      await saveGraphicsSetting(this.home, enabled);
      this.status = '';
      this.graphicsRecovery = false;
    } catch (error) {
      this.hardwareGraphics = previous;
      this.status = '无法保存图形设置';
    } finally {
      this.busy = false;
    }
  }

  private async start(): Promise<void> {
    if (this.busy || this.opening || this.mode !== 0 || !this.ready) return;
    this.busy = true;
    this.opening = true;
    this.status = '';
    this.graphicsRecovery = false;
    try {
      const context = this.context();
      const root = nt.root(this.home);
      const system32 = root + '/Windows/System32';
      const syswow64 = hasWow64(root) ? root + '/Windows/SysWOW64' : '';
      await installSystemComponents(context, system32, syswow64);
      const preference = graphicsPreference(this.home);
      let graphics = await resolveGraphics(this.home, preference);
      this.hardwareGraphics = graphics !== GraphicsMode.Off;
      if (this.hardwareGraphics) {
        try {
          await installGraphicsDrivers(context, system32, syswow64);
        } catch (error) {
          if (preference !== GraphicsMode.Automatic) {
            this.finishStartupFailure('无法启动图形加速');
            return;
          }
          graphics = GraphicsMode.Off;
          this.hardwareGraphics = false;
        }
      }
      const downloaded = await this.downloadFolder;
      const dpi = Math.round(this.getUIContext().vp2px(96) / 24) * 24;
      const timezone = systemDateTime.getTimezoneSync();
      let error = nt.start(this.home, timezone, downloaded, '', dpi, graphics);
      if (error && preference === GraphicsMode.Automatic && this.hardwareGraphics) {
        // A failed launch has no session. Retry without passing a renderer socket.
        console.warn('Windows graphics startup: ' + error);
        this.hardwareGraphics = false;
        error = nt.start(this.home, timezone, downloaded, '', dpi, GraphicsMode.Off);
      }
      if (error) {
        console.error('Windows start: ' + error);
        this.finishStartupFailure('Windows 未能启动，请重试');
      } else {
        this.mode = 1;
        this.autoDesktop = true;
        this.startupDeadline = Date.now() + STARTUP_TIMEOUT_MS;
        nt.setDesktopVisible(this.pageVisible);
      }
    } catch (error) {
      this.finishStartupFailure('无法准备 Windows 桌面，请重试');
    } finally {
      this.busy = false;
    }
  }

  private arrangeWindow(fullscreen: boolean): void {
    this.desktopInput.release();
    this.fullscreen = fullscreen;
    nt.setDesktopVisible(fullscreen && this.pageVisible);
    if (!fullscreen) {
      this.stopDesktopFrames();
      this.desktopFocusRequested = false;
      clearTimeout(this.shutdownTimer);
      this.shutdownRecovery = false;
      this.touchpadMode = false;
      this.desktopInput.setTouchpad(false);
    }
    this.desktopToolsOpen = false;
    this.getUIContext().setKeyboardAvoidMode(fullscreen ? KeyboardAvoidMode.NONE : KeyboardAvoidMode.OFFSET);
    const context = this.context();
    this.windowChange = this.windowChange.then(async () => {
      const current = await window.getLastWindow(context);
      if (fullscreen) {
        try {
          if (current.getWindowStatus() !== window.WindowStatusType.FULL_SCREEN) {
            await current.maximize(window.MaximizePresentation.ENTER_IMMERSIVE_DISABLE_TITLE_AND_DOCK_HOVER);
            this.restoreWindow = true;
          }
        } catch (error) {
          this.restoreWindow = false;
        }
      }
      await current.setWindowLayoutFullScreen(fullscreen).catch(() => {});
      await current.setSpecificSystemBarEnabled('status', !fullscreen).catch(() => {});
      await current.setSpecificSystemBarEnabled('navigation', !fullscreen).catch(() => {});
      await current.setSpecificSystemBarEnabled('navigationIndicator', !fullscreen).catch(() => {});
      if (!fullscreen && this.restoreWindow) {
        this.restoreWindow = false;
        if (current.getWindowStatus() === window.WindowStatusType.FULL_SCREEN) {
          await current.recover();
        }
      }
    }).catch(() => {});
    if (fullscreen) {
      this.focusDesktop();
    }
  }

  private focusDesktop(): void {
    this.desktopFocusRequested = !this.desktopFocused;
  }

  private setDesktopToolsOpen(open: boolean): void {
    // The floating toolbar stays interactive alongside the focused Windows desktop.
    this.desktopToolsOpen = open;
    this.focusDesktop();
  }

  private canFinishPaste(epoch: number, focus: string, revision: number): boolean {
    return this.pageVisible && this.fullscreen && this.mode === 2 && this.clipboardSync &&
      !this.shutdownPrompt && AppStorage.get<boolean>('pocketntForeground') === true &&
      this.clipboardRequestEpoch === epoch && nt.textFocus() === focus && nt.clipboardRevision() === revision;
  }

  private async pasteAfterAuthorization(): Promise<void> {
    if (this.clipboardBusy) return;
    const epoch = this.clipboardRequestEpoch;
    const focus = nt.textFocus();
    const revision = nt.clipboardRevision();
    this.clipboardBusy = true;
    try {
      const board = pasteboard.getSystemPasteboard();
      const host = board.getChangeCount();
      if (!await this.clipboard.checkPermission(this.context()) || !this.canFinishPaste(epoch, focus, revision)) return;
      const data = await board.getData();
      if (!this.canFinishPaste(epoch, focus, revision) || board.getChangeCount() !== host) return;
      const text = data.getPrimaryText();
      if (!text) return;
      const reply = await nt.requestClipboard(text);
      if (this.clipboardRequestEpoch !== epoch) return;
      if (reply.startsWith('pasted ')) {
        this.clipboard.pasted(Number(reply.substring(7)), host);
      } else if (reply === 'too-large') {
        this.getUIContext().getPromptAction().showToast({ message: '剪贴板文本过长' });
      } else {
        this.getUIContext().getPromptAction().showToast({ message: '无法粘贴，请重试' });
      }
    } catch (error) {
      if (this.canFinishPaste(epoch, focus, revision)) {
        this.getUIContext().getPromptAction().showToast({ message: '无法读取鸿蒙剪贴板' });
      }
    } finally {
      this.clipboardBusy = false;
    }
  }

  private resizeDesktop(area: Area): void {
    const width = Number(area.width);
    const height = Number(area.height);
    if (width <= 0 || height <= 0 || (width === this.drawWidth && height === this.drawHeight)) {
      return;
    }
    this.drawWidth = width;
    this.drawHeight = height;
    this.desktopInput.resize(width, height);
    this.scheduleDesktopResize();
  }

  private scheduleDesktopResize(): void {
    clearTimeout(this.resizeTimer);
    if (!this.pageVisible) return;
    this.resizeTimer = setTimeout(() => {
      // Keep touch, cursor, keyboard and tools in VP. Only Windows needs pixels.
      const ui = this.getUIContext();
      this.controller.resizeDesktop(Math.round(ui.vp2px(this.drawWidth)), Math.round(ui.vp2px(this.drawHeight)));
    }, 120);
  }

  private acceptsGamepadInput(): boolean {
    return this.mode === 2 && this.fullscreen && this.pageVisible && this.desktopFocused && !this.shutdownPrompt;
  }

  private handleKey(event: KeyEvent): boolean {
    if (this.mode !== 2) return false;
    if (this.acceptsGamepadInput() && this.desktopInput.gamepads.key(event)) return true;
    if (event.keySource === KeySource.JOYSTICK) return false;
    return this.desktopInput.key(event, this.authorizePaste());
  }

  private authorizePaste(): boolean {
    return this.clipboardSync && this.clipboardPermissionAvailable && this.clipboardPasteAvailable &&
      !this.clipboardReadAllowed && this.fullscreen && !this.shutdownPrompt;
  }

  private workspaceAvailable(): boolean {
    return !this.busy && this.mode === 0 && !this.opening;
  }

  private reinstallWindows(): void {
    if (!this.workspaceAvailable()) return;
    this.setupAgain = true;
    this.status = '';
  }

  private async useCompatibleRendering(): Promise<void> {
    await this.setHardwareGraphics(false);
    if (!this.hardwareGraphics) await this.start();
  }

  private toggleTouchpad(): void {
    this.touchpadMode = !this.touchpadMode;
    this.desktopInput.setTouchpad(this.touchpadMode);
    this.focusDesktop();
  }

  private async closeWindows(): Promise<void> {
    if (this.shutdownPrompt) return;
    this.shutdownPrompt = true;
    this.desktopInput.release();
    try {
      await this.confirmClosingWindows();
    } finally {
      this.shutdownPrompt = false;
      this.focusDesktop();
    }
  }

  private async confirmClosingWindows(): Promise<void> {
    const action = this.getUIContext().getPromptAction();
    const recovery = this.shutdownRecovery;
    const buttons: promptAction.Button[] = [{ text: '取消', color: '#455E74' }, { text: '关闭 Windows', color: '#9D302F' }];
    if (recovery) buttons.push({ text: '强制关闭…', color: '#9D302F' });
    const answer = await action.showDialog({
      title: '关闭 Windows？',
      message: recovery ? '请返回桌面处理 Windows 应用的保存提示。如果桌面无响应，可以强制关闭。' :
        '请保存正在编辑的文件。Windows 关闭后会回到PocketNT首页。',
      buttons: buttons
    });
    if (this.mode !== 2 || !this.fullscreen) return;
    if (answer.index === 2 && recovery) {
      const force = await action.showDialog({
        title: '强制关闭 Windows？', message: '未保存的内容可能丢失。',
        buttons: [{ text: '取消', color: '#455E74' }, { text: '强制关闭', color: '#9D302F' }]
      });
      if (force.index === 1 && this.mode === 2 && this.fullscreen) nt.stop();
    } else if (answer.index === 1) {
      if (nt.launch('pntshell.exe', 'end')) {
        action.showToast({ message: '已请求关闭 Windows' });
        clearTimeout(this.shutdownTimer);
        this.shutdownTimer = setTimeout(() => this.shutdownRecovery = true, SHUTDOWN_RETRY_MS);
      } else {
        this.shutdownRecovery = true;
        action.showToast({ message: '无法发送关闭请求' });
      }
    }
  }

  @Builder
  private ActionButton(label: ResourceStr, action: () => void, primary: boolean, enabled: boolean) {
    Button(label, { type: ButtonType.Normal })
      .constraintSize({ minHeight: 44 }).padding({ left: 16, right: 16, top: 8, bottom: 8 })
      .borderRadius(10).fontSize(15).fontWeight(FontWeight.Medium)
      .backgroundColor(primary ? $r('app.color.workspace_accent') : $r('app.color.workspace_control'))
      .fontColor(primary ? $r('app.color.workspace_on_accent') : $r('app.color.workspace_ink'))
      .enabled(enabled).onClick(action);
  }

  private imageDownloadMessage(): string {
    if (this.imageDownloadStatus) return this.imageDownloadStatus;
    switch (this.imageDownloadState) {
      case ImageDownloadState.Waiting:
        return '等待网络连接';
      case ImageDownloadState.Downloading:
        return '正在从微软下载';
      case ImageDownloadState.Paused:
        return '下载已暂停';
      case ImageDownloadState.Interrupted:
        return '下载中断，请重试';
      case ImageDownloadState.Checking:
        return '正在校验安装镜像';
      case ImageDownloadState.Ready:
        return '安装镜像已校验';
      case ImageDownloadState.Invalid:
        return '安装镜像校验失败，请重新下载';
      default:
        return this.imageDownloadBusy ? '正在准备下载' : '从微软下载安装镜像，约 ' + (this.selectedImage().size / 1e9).toFixed(2) + ' GB';
    }
  }

  @Builder
  private ImageDownloadControls() {
    Text('Windows 11 ' + WINDOWS_VERSION + ' · ' + this.selectedImage().name).fontSize(15).fontColor($r('app.color.workspace_secondary'));
    Text(this.imageDownloadMessage()).fontSize(14).fontColor($r('app.color.workspace_secondary'));
    if (this.downloadInProgress() || this.imageDownloadState === ImageDownloadState.Paused ||
      this.imageDownloadState === ImageDownloadState.Interrupted) {
      Progress({ value: Math.min(100, Math.floor(100 * this.imageDownloadBytes / this.selectedImage().size)), total: 100,
        type: ProgressType.Linear }).width('100%').color($r('app.color.workspace_accent'));
      Text((this.imageDownloadBytes / 1e9).toFixed(2) + ' / ' + (this.selectedImage().size / 1e9).toFixed(2) + ' GB').fontSize(13)
        .fontColor($r('app.color.workspace_secondary'));
    }
    Flex({ alignItems: ItemAlign.Center, wrap: FlexWrap.Wrap,
      space: { main: LengthMetrics.vp(8), cross: LengthMetrics.vp(8) } }) {
      if (this.imageDownloadState === ImageDownloadState.Ready) {
        this.ActionButton($r('app.string.install'), () => void this.inspectDownloadedImage(), true, true);
        this.ActionButton('删除镜像', () => void this.discardImageDownload(), false, true);
      } else if (this.imageDownloadState !== ImageDownloadState.Checking) {
        if (this.downloadInProgress()) {
          this.ActionButton('暂停', () => void this.updateImageDownload(DownloadAction.Pause), false, true);
        } else {
          this.ActionButton(this.imageDownloadState === ImageDownloadState.Paused ? '继续下载' :
            (this.imageDownloadState === ImageDownloadState.Idle ? '开始下载' : '重试下载'),
            () => void this.updateImageDownload(DownloadAction.Start), true, true);
        }
        if (this.downloadInProgress() || this.imageDownloadState === ImageDownloadState.Paused ||
          this.imageDownloadState === ImageDownloadState.Interrupted) {
          this.ActionButton('取消下载', () => void this.discardImageDownload(), false, true);
        }
      }
      this.ActionButton('返回', () => this.showImageDownload = false, false, true);
    }.width('100%');
  }

  @Builder
  private SetupPage() {
    Scroll() {
      Column({ space: 14 }) {
        Text($r('app.string.app_name')).fontSize(28).fontWeight(FontWeight.Medium)
          .fontColor($r('app.color.workspace_ink'));
        if (this.opening) {
          Text($r('app.string.starting_windows')).fontSize(16);
        } else if (this.mode === 3) {
          if (this.installPercent >= 0 && !this.inspecting) {
            Progress({ value: this.installPercent, total: 100, type: ProgressType.Linear }).width('100%');
          }
          Text(this.inspecting ? $r('app.string.checking_image') : this.status).fontSize(16);
        } else if (this.showImageDownload) {
          this.ImageDownloadControls();
        } else if (!this.ready || this.setupAgain) {
          Text($r('app.string.install')).fontSize(22);
          Select(WINDOWS_IMAGES.map((image: WindowsImage): SelectOption => ({ value: image.name })))
            .selected(this.windowsLanguage).value(this.selectedImage().name)
            .accessibilityText($r('app.string.windows_language')).enabled(this.workspaceAvailable() && !this.imageDownloadBusy)
            .onSelect((index: number) => this.selectLanguage(index));
          Row({ space: 8 }) {
            Checkbox({ name: 'windows-terms' }).select(this.acceptedTerms)
              .accessibilityText($r('app.string.accept_windows_terms'))
              .onChange((accepted: boolean) => this.acceptedTerms = accepted);
            Text($r('app.string.accept_windows_terms')).fontSize(15);
          }
          Button($r('app.string.read_windows_terms'), { type: ButtonType.Normal }).onClick(() => {
            void this.context().startAbility({
              action: 'ohos.want.action.viewData', entities: ['entity.system.browsable'], uri: WINDOWS_TERMS
            }).catch(() => {});
          });
          Flex({ wrap: FlexWrap.Wrap, space: { main: LengthMetrics.vp(8), cross: LengthMetrics.vp(8) } }) {
            Button($r('app.string.download_install'))
              .enabled(this.acceptedTerms && !this.busy && this.mode === 0 && !this.opening && !this.imageDownloadBusy)
              .onClick(() => this.openImageDownload());
            Button($r('app.string.choose_file'))
              .enabled(this.acceptedTerms && !this.busy && this.mode === 0 && !this.opening)
              .onClick(() => void this.selectImage());
            if (this.setupAgain) {
              this.ActionButton($r('app.string.cancel'), () => this.setupAgain = false, false, this.workspaceAvailable());
            }
          }
        } else {
          this.ActionButton($r('app.string.start_windows'), () => void this.start(), true, this.workspaceAvailable());
          if (this.graphicsRecovery) {
            this.ActionButton($r('app.string.software_retry'), () => void this.useCompatibleRendering(), false,
              this.workspaceAvailable());
          }
          this.ActionButton($r('app.string.install_again'), () => this.reinstallWindows(), false, this.workspaceAvailable());
        }
        if (this.mode === 0 && this.status) {
          Text(this.status).fontSize(14).fontColor($r('app.color.workspace_secondary'));
        }
      }.alignItems(HorizontalAlign.Start).width('100%').constraintSize({ maxWidth: 580 }).padding(24);
    }.width('100%').height('100%').align(Alignment.Top).backgroundColor($r('app.color.workspace_background'));
  }

  @Builder
  private TouchpadCursor() {
    Circle().width(CURSOR_SIZE).height(CURSOR_SIZE).fill('#9BEBDD').stroke('#153D3E').strokeWidth(2)
      .position({
        x: Math.min(this.drawWidth - CURSOR_SIZE, Math.max(0, this.drawWidth * this.cursorX / 10000 - CURSOR_SIZE / 2)),
        y: Math.min(this.drawHeight - CURSOR_SIZE, Math.max(0, this.drawHeight * this.cursorY / 10000 - CURSOR_SIZE / 2))
      }).hitTestBehavior(HitTestMode.None).accessibilityLevel('no');
  }

  build() {
    Stack({ alignContent: Alignment.TopEnd }) {
      XComponent({ type: XComponentType.SURFACE, controller: this.controller })
        .id(DESKTOP_FOCUS)
        .focusable(this.fullscreen)
        .focusOnTouch(this.fullscreen)
        .width('100%').height('100%').backgroundColor('#071018')
        .onTouch((event: TouchEvent) => {
          if (this.mode === 2) this.desktopInput.touch(event);
        })
        .onMouse((event: MouseEvent) => {
          if (this.mode === 2) this.desktopInput.mouse(event);
        })
        .onAxisEvent((event: AxisEvent) => {
          if (this.mode === 2) this.desktopInput.wheel(event);
        })
        .onFocusAxisEvent((event: FocusAxisEvent) => {
          if (this.acceptsGamepadInput()) this.desktopInput.gamepads.axes(event);
        })
        .onKeyEvent((event: KeyEvent): boolean => this.handleKey(event))
        .onFocus(() => {
          this.desktopFocused = true;
          this.desktopFocusRequested = false;
        })
        .onBlur(() => {
          this.desktopFocused = false;
          this.ime.sync('', this.getUIContext());
          this.desktopInput.release();
        });
      if (this.fullscreen) {
        if (this.touchpadMode && this.cursorVisible) this.TouchpadCursor();
        if (this.mode === 2 && this.drawWidth > 1) {
          DesktopTools({
            open: this.desktopToolsOpen, touchpad: this.touchpadMode,
            onOpen: (open: boolean) => this.setDesktopToolsOpen(open),
            onTouchpad: () => this.toggleTouchpad(),
            onStop: () => void this.closeWindows()
          })
        }
      } else {
        this.SetupPage();
      }
    }.width('100%').height('100%').onAreaChange((_old: Area, area: Area) => this.resizeDesktop(area));
  }
}
