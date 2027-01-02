import { bundleManager, common } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { deviceInfo, pasteboard, systemDateTime } from '@kit.BasicServicesKit';
import { KeyboardAvoidMode, LengthMetrics, promptAction, window } from '@kit.ArkUI';
import { displaySync } from '@kit.ArkGraphics2D';
import nt from 'libpnt_ohos.so';
import { DesktopClipboard, hasClipboardReadDeclaration, loadClipboardSync } from '../desktop/DesktopClipboard';
import { DesktopIme } from '../desktop/DesktopIme';
import { DesktopInput } from '../desktop/DesktopInput';
import { DesktopKeys } from '../desktop/DesktopKeys';
import { DesktopPower } from '../desktop/DesktopPower';
import { DesktopBrightness } from '../desktop/DesktopBrightness';
import { DesktopDisplay, DesktopDisplays } from '../desktop/DesktopDisplays';
import { DEFAULT_SCROLL_SPEED, DesktopSetting, DISPLAY_SCALES, POINTER_SIZES, POINTER_SPEEDS, SCROLL_SPEEDS,
  selectedDesktopOption } from '../desktop/DesktopSettings';
import { DesktopTools } from '../desktop/DesktopTools';
import { GraphicsMode, graphicsPreference, hasWow64, installGraphicsDrivers, installSystemComponents,
  resolveGraphics, saveGraphicsSetting } from '../windows/GuestComponents';
import { ImageDownloadState, WindowsDownload } from '../windows/WindowsDownload';
import { defaultWindowsImage, WINDOWS_IMAGES, WINDOWS_VERSION, WindowsImage } from '../windows/WindowsCatalog';
import { appDownload, changeSharedFolder, sharedFolder, sharedFolderName, SharedDrive,
  supportsSharedFolder } from '../windows/WindowsFiles';
import { professionalEdition } from '../windows/WindowsImages';

const DESKTOP_FOCUS: string = 'windows-desktop';
const STARTUP_TIMEOUT_MS: number = 45_000;
const SHUTDOWN_RETRY_MS: number = 10_000;
const WINDOWS_TERMS: string = 'https://www.microsoft.com/useterms';
enum DownloadAction {
  Restore, Refresh, Start, Pause, Discard
}
enum SetupStep {
  Language, Terms, Image, Ready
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

  resizeDesktop(fallbackWidth: number, fallbackHeight: number, scale: number): void {
    if (!this.currentId) return;
    let rect = this.pendingRect;
    this.pendingRect = undefined;
    try {
      // The page may become visible again after the surface reached its final size.
      const current = this.getXComponentSurfaceRect();
      if (current.surfaceWidth > 0 && current.surfaceHeight > 0) rect = current;
    } catch (_) {}
    const width = rect && rect.surfaceWidth > 0 ? rect.surfaceWidth : fallbackWidth;
    const height = rect && rect.surfaceHeight > 0 ? rect.surfaceHeight : fallbackHeight;
    nt.resizeDesktop(Math.round(width * scale / 100), Math.round(height * scale / 100));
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
  @State private imageDownloadStatus: ResourceStr = '';
  @State private windowsLanguage: number = defaultWindowsImage();
  @State private acceptedTerms: boolean = false;
  @State private setupAgain: boolean = false;
  @State private setupStep: SetupStep = SetupStep.Language;
  @State private taskbarMenuButton: number = 0;
  private imageDownload?: WindowsDownload;
  private imageDownloadTimer: number = -1;
  private imageUri: string = '';
  private startupDeadline: number = 0;
  @State private status: ResourceStr = '';
  @State private installPercent: number = -1;
  @State private touchpadMode: boolean = false;
  @State private nativeTouch: boolean = false;
  @State private displays: DesktopDisplay[] = [];
  @State private activeDisplay: number = -1;
  @State private cursorVisible: boolean = false;
  @State private cursorX: number = 0;
  @State private cursorY: number = 0;
  @State private shutdownRecovery: boolean = false;
  private shutdownTimer: number = -1;
  private shutdownPrompt: boolean = false;
  private reinstallAfterShutdown: boolean = false;
  @State private fullscreen: boolean = false;
  @State private desktopToolsOpen: boolean = false;
  @State private screenKeysOpen: boolean = false;
  @State private keepScreenOn: boolean = false;
  @State private pointerSpeed: number = 100;
  @State private scrollSpeed: number = DEFAULT_SCROLL_SPEED;
  @State private pointerSize: number = 15;
  @State private displayScale: number = 100;
  @State private version: string = '';
  private desktopPreferences?: preferences.Preferences;
  private clipboardBusy: boolean = false;
  @State private clipboardSync: boolean = true;
  @State private clipboardReadAllowed: boolean = false;
  @State private clipboardPasteAvailable: boolean = false;
  @State private clipboardPermissionAvailable: boolean = false;
  @State private hardwareGraphics: boolean = false;
  @State private shareName: string = '';
  @State private drawWidth: number = 1;
  @State private drawHeight: number = 1;
  private resizeTimer: number = -1;
  private restoreWindow: boolean = false;
  private previousOrientation?: window.Orientation;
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
  private desktopBrightness: DesktopBrightness = new DesktopBrightness();
  private sharedDrive: SharedDrive = new SharedDrive();
  private desktopDisplays: DesktopDisplays = new DesktopDisplays((screens: DesktopDisplay[], currentId: number) => {
    this.displays = screens;
    this.activeDisplay = currentId;
  });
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
      void this.loadDesktopSettings();
      void bundleManager.getBundleInfoForSelf(bundleManager.BundleFlag.GET_BUNDLE_INFO_DEFAULT)
        .then((info: bundleManager.BundleInfo) => this.version = info.versionName).catch(() => {});
      void sharedFolder(this.context()).then((uri: string) => this.shareName = sharedFolderName(uri)).catch(() => {});
      void loadClipboardSync(this.context()).then((enabled: boolean) => this.clipboardSync = enabled).catch(() => {});
      void hasClipboardReadDeclaration().then((available: boolean) => this.clipboardPermissionAvailable = available)
        .catch(() => {});
      nt.onFrameAvailable(() => this.requestDesktopFrame());
      this.timer = setInterval(() => this.tick(), 33);
      if (this.ready && !AppStorage.get<boolean>('pocketntGuestTests')) void this.start();
    } catch (error) {
      this.status = $r('app.string.home_unavailable');
    }
  }

  aboutToDisappear(): void {
    clearInterval(this.timer);
    clearInterval(this.imageDownloadTimer);
    clearTimeout(this.resizeTimer);
    clearTimeout(this.shutdownTimer);
    this.pageVisible = false;
    this.applyKeepScreenOn();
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
    this.desktopBrightness.detach();
    this.sharedDrive.close();
    this.desktopDisplays.detach();
    nt.stop();
  }

  onPageHide(): void {
    clearTimeout(this.resizeTimer);
    this.pageVisible = false;
    this.screenKeysOpen = false;
    this.applyKeepScreenOn();
    nt.setDesktopVisible(false);
    this.stopDesktopFrames();
    this.clipboardRequestEpoch++;
    this.clipboard.setActive(false);
    this.ime.sync('', this.getUIContext());
    this.desktopInput.release();
  }

  onPageShow(): void {
    this.pageVisible = true;
    this.applyKeepScreenOn();
    this.scheduleDesktopResize();
    void this.desktopInput.gamepads.refresh();
    this.desktopPower.refresh();
    void this.sharedDrive.refresh();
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
    if ((!this.ready || this.setupAgain) && this.workspaceAvailable() && !this.showImageDownload) {
      if (this.setupStep === SetupStep.Image) this.setupStep = SetupStep.Terms;
      else if (this.setupStep === SetupStep.Terms) this.setupStep = SetupStep.Language;
      else if (this.setupStep === SetupStep.Language && this.setupAgain) this.setupAgain = false;
      else return false;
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
    if (state === 2 && this.fullscreen && this.pageVisible) {
      this.taskbarMenuButton = nt.taskbarMenuButton();
      if (nt.takeMenuRequest() && !this.shutdownPrompt) this.setDesktopToolsOpen(true);
    }
    this.desktopPower.session(state === 1 || state === 2);
    this.desktopBrightness.update(state === 2 && this.fullscreen && this.pageVisible);
    // Keep the same controller slots while reconnecting to a running session.
    if (state !== 1) this.desktopInput.gamepads.session(state === 2);
    this.desktopInput.syncTouchScreen(state === 2);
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
      if (state === 0) this.sharedDrive.close();
      if (state === 0 && previous === 3) {
        if (this.inspecting) {
          void this.finishImageInspection();
        } else {
          this.ready = this.hasWindows();
          if (this.ready && nt.root(this.home) !== this.importRoot) {
            this.status = '';
            this.setupAgain = false;
            this.setupStep = SetupStep.Ready;
          } else {
            this.status = $r('app.string.install_failed');
          }
        }
      } else if (state === 0 && previous !== 0) {
        this.clipboardRequestEpoch++;
        this.clipboard.resetSession();
        if (this.opening) {
          this.finishStartupFailure($r('app.string.start_failed'));
        } else if (this.fullscreen) {
          this.arrangeWindow(false);
          if (this.reinstallAfterShutdown) this.reinstallWindows();
          this.reinstallAfterShutdown = false;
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
        this.finishStartupFailure($r('app.string.shell_failed'));
      }
    } else if (Date.now() >= this.startupDeadline) {
      this.finishStartupFailure($r('app.string.shell_timeout'));
    }
  }

  private finishStartupFailure(message: ResourceStr): void {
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
          this.status = $r('app.string.installing_windows');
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
        this.status = $r('app.string.choose_supported_image');
        return;
      }
      await this.inspectImage(uri);
    } catch (_) {
      this.status = $r('app.string.image_read_failed');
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
        this.status = $r('app.string.checking_image');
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
        console.error('Image inspection: ' + error);
        this.status = $r('app.string.image_read_failed');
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
        this.imageDownloadStatus = $r('app.string.download_space');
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
      this.imageDownloadStatus = $r('app.string.download_error');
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
      this.status = $r('app.string.download_read_failed');
    } finally {
      this.busy = false;
    }
  }

  private async discardImageDownload(): Promise<void> {
    const cached = this.imageDownloadState === ImageDownloadState.Ready;
    const answer = await this.getUIContext().getPromptAction().showDialog({
      title: cached ? $r('app.string.delete_image_title') : $r('app.string.cancel_download_title'),
      message: cached ? $r('app.string.delete_image_note') : $r('app.string.cancel_download_note'),
      buttons: [{ text: $r('app.string.back'), color: '#455E74' }, { text: $r('app.string.delete'), color: '#9D302F' }]
    });
    if (answer.index !== 1) return;
    await this.updateImageDownload(DownloadAction.Discard);
    if (this.imageDownloadState === ImageDownloadState.Idle) this.showImageDownload = false;
  }

  private async finishImageInspection(): Promise<void> {
    this.busy = true;
    const log = await fs.readText(this.home + '/image-editions.log', { length: 128 * 1024 }).catch(() => '');
    const edition = professionalEdition(log, this.selectedImage().culture);
    this.inspecting = false;
    this.busy = false;
    if (!edition) {
      this.imageUri = '';
      this.status = $r('app.string.bad_edition');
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
          title: $r('app.string.reinstall_title'),
          message: $r('app.string.reinstall_confirm'),
          buttons: [{ text: $r('app.string.cancel'), color: '#455E74' }, { text: $r('app.string.install_again'), color: '#9D302F' }]
        }).catch(() => undefined);
        if (answer?.index !== 1) return;
      }
      const image = await fs.open(this.imageUri, fs.OpenMode.READ_ONLY);
      try {
        this.importRoot = nt.root(this.home);
        const error = nt.install(image.fd, this.home, edition, false, this.ready);
        if (error) {
          console.error('Windows installation: ' + error);
          this.status = $r('app.string.install_failed');
        } else {
          this.installTotal = 0;
          this.installPercent = -1;
          this.nextInstallUpdate = Date.now() + 750;
          this.mode = 3;
          this.status = $r('app.string.prepare_install');
        }
      } finally {
        await fs.close(image);
      }
    } catch (_) {
      this.status = $r('app.string.image_open_failed');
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
      this.status = $r('app.string.graphics_setting_failed');
    } finally {
      this.busy = false;
    }
  }

  private async chooseSharedFolder(remove: boolean): Promise<void> {
    if (!this.workspaceAvailable()) return;
    this.busy = true;
    try {
      this.shareName = sharedFolderName(await changeSharedFolder(this.context(), remove));
      this.status = '';
    } catch (error) {
      this.status = $r('app.string.share_failed');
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
            this.finishStartupFailure($r('app.string.graphics_start_failed'));
            return;
          }
          graphics = GraphicsMode.Off;
          this.hardwareGraphics = false;
        }
      }
      const downloaded = await this.downloadFolder;
      const share = await sharedFolder(context).then((uri: string) => this.sharedDrive.open(this.home, uri))
        .catch(() => '');
      if (this.shareName && !share) {
        this.getUIContext().getPromptAction().showToast({ message: $r('app.string.share_unavailable') });
      }
      const dpi = Math.round(this.getUIContext().vp2px(96) / 24) * 24;
      const timezone = systemDateTime.getTimezoneSync();
      let error = nt.start(this.home, timezone, downloaded, share, dpi, graphics);
      if (error && preference === GraphicsMode.Automatic && this.hardwareGraphics) {
        // A failed launch has no session. Retry without passing a renderer socket.
        console.warn('Windows graphics startup: ' + error);
        this.hardwareGraphics = false;
        error = nt.start(this.home, timezone, downloaded, share, dpi, GraphicsMode.Off);
      }
      if (error) {
        console.error('Windows start: ' + error);
        this.finishStartupFailure($r('app.string.start_failed'));
      } else {
        this.mode = 1;
        this.autoDesktop = true;
        this.startupDeadline = Date.now() + STARTUP_TIMEOUT_MS;
        nt.setDesktopVisible(this.pageVisible);
      }
    } catch (error) {
      this.finishStartupFailure($r('app.string.desktop_prepare_failed'));
    } finally {
      this.busy = false;
    }
  }

  private arrangeWindow(fullscreen: boolean): void {
    this.desktopInput.release();
    this.fullscreen = fullscreen;
    nt.setDesktopVisible(fullscreen && this.pageVisible);
    if (!fullscreen) {
      this.desktopBrightness.detach();
      this.desktopDisplays.detach();
      this.screenKeysOpen = false;
      this.taskbarMenuButton = 0;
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
      if (fullscreen && this.fullscreen) this.desktopBrightness.attach(current);
      if (fullscreen && this.fullscreen && deviceInfo.deviceType !== 'phone') this.desktopDisplays.attach(current);
      if (deviceInfo.deviceType === 'phone') {
        await this.orientPhone(current, fullscreen).catch(() => {});
      } else if (fullscreen) {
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
    this.applyKeepScreenOn();
    if (fullscreen) {
      this.focusDesktop();
    }
  }

  private async orientPhone(current: window.Window, fullscreen: boolean): Promise<void> {
    if (fullscreen) {
      this.previousOrientation = current.getPreferredOrientation();
      await current.setPreferredOrientation(window.Orientation.AUTO_ROTATION_LANDSCAPE);
    } else if (this.previousOrientation !== undefined) {
      await current.setPreferredOrientation(this.previousOrientation);
      this.previousOrientation = undefined;
    }
  }

  private focusDesktop(): void {
    this.desktopFocusRequested = !this.desktopFocused;
  }

  private setDesktopToolsOpen(open: boolean): void {
    if (open) {
      this.screenKeysOpen = false;
      this.desktopInput.release();
    }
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
        this.getUIContext().getPromptAction().showToast({ message: $r('app.string.paste_too_large') });
      } else {
        this.getUIContext().getPromptAction().showToast({ message: $r('app.string.paste_failed') });
      }
    } catch (error) {
      if (this.canFinishPaste(epoch, focus, revision)) {
        this.getUIContext().getPromptAction().showToast({ message: $r('app.string.clipboard_unavailable') });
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
      this.controller.resizeDesktop(ui.vp2px(this.drawWidth), ui.vp2px(this.drawHeight), this.displayScale);
    }, 120);
  }

  private async loadDesktopSettings(): Promise<void> {
    try {
      const store = await preferences.getPreferences(this.context(), 'desktop');
      this.desktopPreferences = store;
      this.keepScreenOn = store.getSync(DesktopSetting.KeepScreenOn, false) === true;
      this.nativeTouch = store.getSync(DesktopSetting.NativeTouch, false) === true;
      this.desktopInput.setNativeTouch(this.nativeTouch);
      this.pointerSpeed = selectedDesktopOption(store, DesktopSetting.PointerSpeed, POINTER_SPEEDS, 100);
      this.scrollSpeed = selectedDesktopOption(store, DesktopSetting.ScrollSpeed, SCROLL_SPEEDS, DEFAULT_SCROLL_SPEED);
      this.pointerSize = selectedDesktopOption(store, DesktopSetting.PointerSize, POINTER_SIZES, 15);
      this.displayScale = selectedDesktopOption(store, DesktopSetting.DisplayScale, DISPLAY_SCALES, 100);
      this.desktopInput.setTouchpadSpeeds(this.pointerSpeed / 100, this.scrollSpeed / 100);
      this.scheduleDesktopResize();
      this.applyKeepScreenOn();
    } catch (_) {}
  }

  private saveDesktopSetting(setting: DesktopSetting, value: number | boolean): void {
    const store = this.desktopPreferences;
    if (!store) return;
    try {
      store.putSync(setting, value);
      void store.flush().catch(() => {});
    } catch (_) {}
  }

  private changeDesktopSetting(setting: DesktopSetting, value: number): void {
    switch (setting) {
      case DesktopSetting.PointerSpeed:
        this.pointerSpeed = value;
        break;
      case DesktopSetting.ScrollSpeed:
        this.scrollSpeed = value;
        break;
      case DesktopSetting.PointerSize:
        this.pointerSize = value;
        break;
      case DesktopSetting.DisplayScale:
        this.displayScale = value;
        this.scheduleDesktopResize();
        break;
      default: return;
    }
    if (setting === DesktopSetting.PointerSpeed || setting === DesktopSetting.ScrollSpeed) {
      this.desktopInput.setTouchpadSpeeds(this.pointerSpeed / 100, this.scrollSpeed / 100);
    }
    this.saveDesktopSetting(setting, value);
  }

  private applyKeepScreenOn(): void {
    const context = this.context();
    this.windowChange = this.windowChange.then(async () => {
      const current = await window.getLastWindow(context);
      await current.setWindowKeepScreenOn(this.keepScreenOn && this.fullscreen && this.pageVisible);
    }).catch(() => {});
  }

  private toggleKeepScreenOn(): void {
    this.keepScreenOn = !this.keepScreenOn;
    this.saveDesktopSetting(DesktopSetting.KeepScreenOn, this.keepScreenOn);
    this.applyKeepScreenOn();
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
    this.setupStep = SetupStep.Language;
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

  private toggleNativeTouch(): void {
    this.nativeTouch = !this.nativeTouch;
    if (this.nativeTouch && this.touchpadMode) this.toggleTouchpad();
    this.desktopInput.setNativeTouch(this.nativeTouch);
    this.saveDesktopSetting(DesktopSetting.NativeTouch, this.nativeTouch);
    this.focusDesktop();
  }

  private moveDesktop(id: number): void {
    this.desktopInput.release();
    this.windowChange = this.windowChange.then(async () => {
      if (!this.fullscreen) return;
      if (!await this.desktopDisplays.move(id)) {
        this.getUIContext().getPromptAction().showToast({ message: $r('app.string.desktop_output_failed') });
      }
      this.scheduleDesktopResize();
      this.focusDesktop();
    }).catch(() => {});
  }

  private async closeWindows(reinstall: boolean = false): Promise<void> {
    if (this.shutdownPrompt) return;
    this.shutdownPrompt = true;
    this.desktopInput.release();
    try {
      await this.confirmClosingWindows(reinstall);
    } finally {
      this.shutdownPrompt = false;
      this.focusDesktop();
    }
  }

  private async confirmClosingWindows(reinstall: boolean): Promise<void> {
    const action = this.getUIContext().getPromptAction();
    const recovery = this.shutdownRecovery;
    const buttons: promptAction.Button[] = [{ text: $r('app.string.cancel'), color: '#455E74' },
      { text: $r('app.string.stop_windows'), color: '#9D302F' }];
    if (recovery) buttons.push({ text: $r('app.string.force_stop_more'), color: '#9D302F' });
    const answer = await action.showDialog({
      title: reinstall ? $r('app.string.install_again') : $r('app.string.stop_title'),
      message: recovery ? $r('app.string.stop_recovery') : $r('app.string.stop_message'),
      buttons: buttons
    });
    if (this.mode !== 2 || !this.fullscreen) return;
    if (answer.index === 2 && recovery) {
      const force = await action.showDialog({
        title: $r('app.string.force_stop_title'), message: $r('app.string.force_stop_note'),
        buttons: [{ text: $r('app.string.cancel'), color: '#455E74' }, { text: $r('app.string.force_stop'), color: '#9D302F' }]
      });
      if (force.index === 1 && this.mode === 2 && this.fullscreen) {
        this.reinstallAfterShutdown = reinstall;
        nt.stop();
      }
    } else if (answer.index === 1) {
      if (nt.launch('pntshell.exe', 'end')) {
        this.reinstallAfterShutdown = reinstall;
        action.showToast({ message: $r('app.string.stop_requested') });
        clearTimeout(this.shutdownTimer);
        this.shutdownTimer = setTimeout(() => this.shutdownRecovery = true, SHUTDOWN_RETRY_MS);
      } else {
        this.shutdownRecovery = true;
        action.showToast({ message: $r('app.string.stop_failed') });
      }
    }
  }

  @Builder
  private ActionButton(label: ResourceStr, action: () => void, primary: boolean, enabled: boolean) {
    Button(label, { type: ButtonType.Normal })
      .constraintSize({ minHeight: 44 }).padding({ left: 16, right: 16, top: 8, bottom: 8 })
      .borderRadius(6).fontSize(15).fontWeight(FontWeight.Medium)
      .backgroundColor(primary ? $r('app.color.workspace_accent') : $r('app.color.setup_button'))
      .fontColor(primary ? $r('app.color.workspace_on_accent') : $r('app.color.workspace_ink'))
      .enabled(enabled).onClick(action);
  }

  private imageDownloadMessage(): ResourceStr {
    if (this.imageDownloadStatus) return this.imageDownloadStatus;
    switch (this.imageDownloadState) {
      case ImageDownloadState.Waiting:
        return $r('app.string.download_wait');
      case ImageDownloadState.Downloading:
        return $r('app.string.downloading');
      case ImageDownloadState.Paused:
        return $r('app.string.download_paused');
      case ImageDownloadState.Interrupted:
        return $r('app.string.download_interrupted');
      case ImageDownloadState.Checking:
        return $r('app.string.checking_image');
      case ImageDownloadState.Ready:
        return $r('app.string.image_verified');
      case ImageDownloadState.Invalid:
        return $r('app.string.image_invalid');
      default:
        return this.imageDownloadBusy ? $r('app.string.download_prepare') : $r('app.string.download_size', (this.selectedImage().size / 1e9).toFixed(2));
    }
  }

  @Builder
  private ImageDownloadControls() {
    Text($r('app.string.image_description', WINDOWS_VERSION, this.selectedImage().name)).fontSize(15)
      .fontColor($r('app.color.workspace_secondary'));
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
        this.ActionButton($r('app.string.delete_image'), () => void this.discardImageDownload(), false, true);
      } else if (this.imageDownloadState !== ImageDownloadState.Checking) {
        if (this.downloadInProgress()) {
          this.ActionButton($r('app.string.pause'), () => void this.updateImageDownload(DownloadAction.Pause), false, true);
        } else {
          this.ActionButton(this.imageDownloadState === ImageDownloadState.Paused ? $r('app.string.resume_download') :
            (this.imageDownloadState === ImageDownloadState.Idle ? $r('app.string.start_download') : $r('app.string.retry_download')),
            () => void this.updateImageDownload(DownloadAction.Start), true, true);
        }
        if (this.downloadInProgress() || this.imageDownloadState === ImageDownloadState.Paused ||
          this.imageDownloadState === ImageDownloadState.Interrupted) {
          this.ActionButton($r('app.string.cancel_download'), () => void this.discardImageDownload(), false, true);
        }
      }
      this.ActionButton($r('app.string.back'), () => this.showImageDownload = false, false, true);
    }.width('100%');
  }

  @Builder
  private SetupHeading(title: ResourceStr, detail?: ResourceStr) {
    Text(title).fontSize(26).fontColor($r('app.color.workspace_ink')).accessibilityGroup(true);
    if (detail) Text(detail).fontSize(15).fontColor($r('app.color.workspace_secondary')).margin({ bottom: 4 });
  }

  @Builder
  private SetupPages() {
    if (this.opening) {
      this.SetupHeading($r('app.string.starting_windows'));
      LoadingProgress().width(32).height(32).color($r('app.color.workspace_accent'));
    } else if (this.mode === 3 || this.showImageDownload) {
      this.SetupHeading($r('app.string.installing_windows'), $r('app.string.installing_note'));
      Column({ space: 10 }) {
        if (this.showImageDownload) {
          this.ImageDownloadControls();
        } else {
          Text(this.inspecting ? $r('app.string.checking_image') : $r('app.string.unpacking_windows'))
            .fontSize(15).fontColor($r('app.color.workspace_ink'));
          if (this.installPercent >= 0 && !this.inspecting) {
            Progress({ value: this.installPercent, total: 100, type: ProgressType.Linear })
              .width('100%').color($r('app.color.workspace_accent'));
          }
          if (this.status) Text(this.status).fontSize(14).fontColor($r('app.color.workspace_secondary'));
        }
      }.alignItems(HorizontalAlign.Start).width('100%').padding({ left: 16, right: 16, top: 12, bottom: 12 })
        .borderRadius(12).backgroundColor($r('app.color.workspace_control'));
    } else if (this.setupStep === SetupStep.Ready) {
      this.SetupHeading($r('app.string.windows_ready'), $r('app.string.windows_ready_about'));
      Column({ space: 8 }) {
        Text($r('app.string.ready_touch'));
        Text($r('app.string.ready_menu'));
      }.alignItems(HorizontalAlign.Start).width('100%').padding(16).borderRadius(12)
        .backgroundColor($r('app.color.workspace_control'));
      this.ActionButton($r('app.string.start_windows'), () => void this.start(), true, this.workspaceAvailable());
    } else if (!this.ready || this.setupAgain) {
      if (this.setupStep === SetupStep.Language) {
        this.SetupHeading(this.setupAgain ? $r('app.string.install_again') : $r('app.string.welcome'),
          this.setupAgain ? $r('app.string.reinstall_note') : $r('app.string.welcome_note'));
        Select(WINDOWS_IMAGES.map((image: WindowsImage): SelectOption => ({ value: image.name })))
          .selected(this.windowsLanguage).value(this.selectedImage().name)
          .accessibilityText($r('app.string.windows_language')).enabled(this.workspaceAvailable() && !this.imageDownloadBusy)
          .onSelect((index: number) => this.selectLanguage(index));
        Text($r('app.string.language_note')).fontSize(13).fontColor($r('app.color.workspace_secondary'));
        Row({ space: 8 }) {
          this.ActionButton($r('app.string.next'), () => this.setupStep = SetupStep.Terms, true, this.workspaceAvailable());
          if (this.setupAgain) this.ActionButton($r('app.string.cancel'), () => this.setupAgain = false, false, this.workspaceAvailable());
        }
      } else if (this.setupStep === SetupStep.Terms) {
        this.SetupHeading($r('app.string.before_start'));
        Text($r('app.string.license_note')).fontSize(15).fontColor($r('app.color.workspace_ink')).width('100%')
          .padding(16).borderRadius(12).backgroundColor($r('app.color.workspace_control'));
        Row({ space: 8 }) {
          Checkbox({ name: 'windows-terms' }).select(this.acceptedTerms)
            .accessibilityText($r('app.string.accept_windows_terms'))
            .onChange((accepted: boolean) => this.acceptedTerms = accepted);
          Text($r('app.string.accept_windows_terms')).fontSize(15).layoutWeight(1)
            .onClick(() => this.acceptedTerms = !this.acceptedTerms);
        }.width('100%');
        Flex({ wrap: FlexWrap.Wrap, space: { main: LengthMetrics.vp(8), cross: LengthMetrics.vp(8) } }) {
          Button($r('app.string.next'), { type: ButtonType.Normal }).fontSize(15).height(44).borderRadius(6)
            .backgroundColor($r('app.color.workspace_accent')).fontColor($r('app.color.workspace_on_accent'))
            .enabled(this.acceptedTerms && !this.busy).onClick(() => this.setupStep = SetupStep.Image);
          this.ActionButton($r('app.string.read_windows_terms'), () => {
            void this.context().startAbility({
              action: 'ohos.want.action.viewData', entities: ['entity.system.browsable'], uri: WINDOWS_TERMS
            }).catch(() => {});
          }, false, true);
          this.ActionButton($r('app.string.back'), () => this.setupStep = SetupStep.Language, false, true);
        }.width('100%');
      } else {
        this.SetupHeading($r('app.string.get_windows'),
          $r('app.string.image_description', WINDOWS_VERSION, this.selectedImage().name));
        Row({ space: 12 }) {
          Column({ space: 4 }) {
            Text(this.imageDownloadState === ImageDownloadState.Ready ? $r('app.string.image_here') :
              $r('app.string.download_from_microsoft')).fontSize(16).fontWeight(FontWeight.Medium);
            Text(this.imageDownloadMessage()).fontSize(14).fontColor($r('app.color.workspace_secondary'));
          }.layoutWeight(1).alignItems(HorizontalAlign.Start);
          Button(this.imageDownloadState === ImageDownloadState.Ready ? $r('app.string.install') :
            ($r('app.string.download_install')), { type: ButtonType.Normal }).fontSize(15).height(44).borderRadius(6)
            .backgroundColor($r('app.color.workspace_accent')).fontColor($r('app.color.workspace_on_accent'))
            .enabled(this.acceptedTerms && !this.busy && !this.imageDownloadBusy)
            .onClick(() => this.openImageDownload());
        }.width('100%').padding(16).borderRadius(12).backgroundColor($r('app.color.workspace_control'));
        Row({ space: 12 }) {
          Column({ space: 4 }) {
            Text($r('app.string.have_image')).fontSize(16).fontWeight(FontWeight.Medium);
            Text($r('app.string.have_image_note')).fontSize(14).fontColor($r('app.color.workspace_secondary'));
          }.layoutWeight(1).alignItems(HorizontalAlign.Start);
          this.ActionButton($r('app.string.choose_file'), () => void this.selectImage(), false, !this.busy && !this.imageDownloadBusy);
        }.width('100%').padding(16).borderRadius(12).backgroundColor($r('app.color.workspace_control'));
        Row({ space: 8 }) {
          this.ActionButton($r('app.string.windows_language'), () => this.setupStep = SetupStep.Language, false, !this.busy);
          this.ActionButton($r('app.string.back'), () => this.setupStep = SetupStep.Terms, false, !this.busy);
        }
      }
    } else {
      this.SetupHeading($r('app.string.app_name'));
      this.ActionButton($r('app.string.start_windows'), () => void this.start(), true, this.workspaceAvailable());
      if (supportsSharedFolder()) {
        Row({ space: 8 }) {
          Text(this.shareName ? $r('app.string.share_name', this.shareName) : $r('app.string.share_title'))
            .layoutWeight(1).maxLines(1).textOverflow({ overflow: TextOverflow.Ellipsis });
          this.ActionButton($r('app.string.share_choose'), () => void this.chooseSharedFolder(false), false,
            this.workspaceAvailable());
          if (this.shareName) {
            this.ActionButton($r('app.string.share_remove'), () => void this.chooseSharedFolder(true), false,
              this.workspaceAvailable());
          }
        }.width('100%').padding(12).borderRadius(12).backgroundColor($r('app.color.workspace_control'));
      }
      if (this.graphicsRecovery) {
        this.ActionButton($r('app.string.software_retry'), () => void this.useCompatibleRendering(), false, this.workspaceAvailable());
      }
      this.ActionButton($r('app.string.install_again'), () => this.reinstallWindows(), false, this.workspaceAvailable());
    }
    if (this.mode === 0 && this.status) {
      Text(this.status).fontSize(14).fontColor($r('app.color.setup_warning'));
    }
  }

  @Builder
  private SetupPage() {
    Scroll() {
      Column({ space: 12 }) {
        this.SetupPages();
      }.alignItems(HorizontalAlign.Start).width('100%').constraintSize({ maxWidth: 640 })
        .padding({ left: 32, right: 32, top: 20, bottom: 20 });
    }.width('100%').height('100%').align(Alignment.Center).backgroundColor($r('app.color.workspace_background'));
  }

  @Builder
  private TouchpadCursor() {
    Circle().width(this.pointerSize).height(this.pointerSize).fill('#9BEBDD').stroke('#153D3E').strokeWidth(2)
      .position({
        x: Math.min(this.drawWidth - this.pointerSize, Math.max(0, this.drawWidth * this.cursorX / 10000 - this.pointerSize / 2)),
        y: Math.min(this.drawHeight - this.pointerSize, Math.max(0, this.drawHeight * this.cursorY / 10000 - this.pointerSize / 2))
      }).hitTestBehavior(HitTestMode.None).accessibilityLevel('no');
  }

  build() {
    Stack({ alignContent: Alignment.Start }) {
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
        if (this.screenKeysOpen && this.mode === 2) {
          Stack({ alignContent: Alignment.Bottom }) {
            DesktopKeys({
              onKey: (key: number, modifiers: number[]) => this.desktopInput.screenKey(key, modifiers),
              onClose: () => this.screenKeysOpen = false
            });
          }.width('100%').height('100%').padding({ bottom: 56 }).hitTestBehavior(HitTestMode.Transparent);
        }
        if (this.mode === 2 && this.drawWidth > 1) {
          DesktopTools({
            open: this.desktopToolsOpen, taskbarAvailable: this.taskbarMenuButton > 0, touchpad: this.touchpadMode,
            nativeTouch: this.nativeTouch,
            displays: this.displays, activeDisplay: this.activeDisplay,
            keepScreenOn: this.keepScreenOn, pointerSpeed: this.pointerSpeed, scrollSpeed: this.scrollSpeed,
            pointerSize: this.pointerSize, displayScale: this.displayScale, version: this.version,
            onOpen: (open: boolean) => this.setDesktopToolsOpen(open),
            onTouchpad: () => this.toggleTouchpad(),
            onNativeTouch: () => this.toggleNativeTouch(),
            onDisplay: (id: number) => this.moveDesktop(id),
            onScreenKeys: () => this.screenKeysOpen = true,
            onKeepScreenOn: () => this.toggleKeepScreenOn(),
            onSetting: (setting: DesktopSetting, value: number) => this.changeDesktopSetting(setting, value),
            onKeyboard: () => {
              void this.ime.show().then((shown: boolean) => {
                if (!shown) this.getUIContext().getPromptAction().showToast({ message: $r('app.string.focus_text') });
              });
            },
            onWindowsKey: () => nt.key(0x5B),
            onReinstall: () => void this.closeWindows(true),
            onStop: () => void this.closeWindows()
          })
        }
      } else {
        this.SetupPage();
      }
    }.width('100%').height('100%').onAreaChange((_old: Area, area: Area) => this.resizeDesktop(area));
  }
}
