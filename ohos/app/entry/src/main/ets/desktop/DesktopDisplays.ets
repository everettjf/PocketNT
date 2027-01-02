import { display, window } from '@kit.ArkUI';

export interface DesktopDisplay {
  id: number;
  label: string;
}

export class DesktopDisplays {
  private current?: window.Window;
  private generation: number = 0;
  private readonly changed: () => void = () => { void this.refresh(); };
  private readonly onUpdate: (screens: DesktopDisplay[], currentId: number) => void;

  constructor(onUpdate: (screens: DesktopDisplay[], currentId: number) => void) {
    this.onUpdate = onUpdate;
  }

  attach(current: window.Window): void {
    this.detach();
    this.current = current;
    try {
      display.on('add', this.changed);
      display.on('remove', this.changed);
      display.on('change', this.changed);
      current.on('displayIdChange', this.changed);
    } catch (_) {
      // Initial enumeration also works on devices without change notifications.
    }
    void this.refresh();
  }

  detach(): void {
    const current = this.current;
    this.current = undefined;
    ++this.generation;
    if (current) {
      try { display.off('add', this.changed); } catch (_) {}
      try { display.off('remove', this.changed); } catch (_) {}
      try { display.off('change', this.changed); } catch (_) {}
      try { current.off('displayIdChange', this.changed); } catch (_) {}
    }
    this.onUpdate([], -1);
  }

  private async refresh(): Promise<void> {
    const current = this.current;
    if (!current) return;
    const generation = ++this.generation;
    try {
      const displays = await display.getAllDisplays();
      if (generation !== this.generation) return;
      const screens = displays.map((screen: display.Display): DesktopDisplay => ({
        id: screen.id, label: screen.name + ' · ' + screen.width + ' × ' + screen.height
      }));
      this.onUpdate(screens, current.getWindowProperties().displayId ?? display.getDefaultDisplaySync().id);
    } catch (_) {
      if (generation === this.generation) this.onUpdate([], -1);
    }
  }

  async move(id: number): Promise<boolean> {
    const current = this.current;
    if (!current) return false;
    let fullscreen = false;
    try {
      if (!(await display.getAllDisplays()).some((screen: display.Display) => screen.id === id)) return false;
      if (this.current !== current) return false;
      if (current.getWindowProperties().displayId === id) return true;
      fullscreen = current.getWindowStatus() === window.WindowStatusType.FULL_SCREEN;
      if (fullscreen) await current.recover();
      if (this.current !== current || current.getWindowStatus() !== window.WindowStatusType.FLOATING) return false;
      await current.moveWindowToGlobal(0, 0, { displayId: id });
      return current.getWindowProperties().displayId === id;
    } catch (_) {
      return false;
    } finally {
      if (fullscreen && this.current === current) {
        await current.maximize(window.MaximizePresentation.ENTER_IMMERSIVE_DISABLE_TITLE_AND_DOCK_HOVER)
          .catch(() => {});
      }
      await this.refresh();
    }
  }
}
