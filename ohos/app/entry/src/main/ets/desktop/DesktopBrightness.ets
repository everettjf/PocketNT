import { display, window } from '@kit.ArkUI';
import { deviceInfo } from '@kit.BasicServicesKit';
import nt from 'libpnt_ohos.so';

export class DesktopBrightness {
  private current?: window.Window;
  private previous: number = -1;
  private override: boolean = false;
  private nextRead: number = 0;
  private change: Promise<void> = Promise.resolve();
  private pending: number = -1;
  private applying: boolean = false;
  private supported: boolean = true;

  attach(current: window.Window): void {
    this.current = current;
    try { this.previous = current.getWindowProperties().brightness; } catch (_) { this.previous = -1; }
    this.supported = true;
    this.nextRead = 0;
  }

  detach(): void {
    const current = this.current;
    const previous = this.previous;
    this.current = undefined;
    this.pending = -1;
    nt.setBrightnessStatus(-1, false, false);
    if (current) {
      this.change = this.change.then(async () => {
        if (this.override) {
          this.override = false;
          await current.setWindowBrightness(previous);
        }
      }).catch(() => {});
    }
  }

  update(visible: boolean): void {
    const current = this.current;
    if (!current || !visible) return;
    const request = nt.takeBrightnessRequest();
    if (request >= 0) this.pending = request;
    if (!this.applying && this.pending >= 0) {
      const percent = this.pending;
      this.pending = -1;
      this.applying = true;
      this.change = this.change.then(async () => {
        if (this.current !== current) return;
        await current.setWindowBrightness(percent === 0 ? -1 : percent / 100);
        this.override = percent !== 0 || this.previous !== -1;
      }).catch(() => {
        if (this.current === current) this.supported = false;
      }).finally(() => {
        this.applying = false;
        this.nextRead = 0;
      });
    }
    if (Date.now() < this.nextRead) return;
    this.nextRead = Date.now() + 1500;
    try {
      const properties = current.getWindowProperties();
      const physical = properties.displayId ?? display.getDefaultDisplaySync().id;
      let position: number | undefined = properties.brightness >= 0 ? properties.brightness : undefined;
      if (position === undefined && deviceInfo.sdkApiVersion >= 26) {
        try { position = display.getBrightnessInfo(physical).brightnessPosition; } catch (_) {}
      }
      const percent = position === undefined ? -1 : Math.round(position * 100);
      nt.setBrightnessStatus(percent, properties.brightness >= 0, this.supported);
    } catch (_) {
      nt.setBrightnessStatus(-1, false, false);
    }
  }
}
