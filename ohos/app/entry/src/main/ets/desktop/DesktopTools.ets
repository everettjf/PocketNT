import { DEFAULT_SCROLL_SPEED, DesktopSetting, DISPLAY_SCALES, POINTER_SIZES, POINTER_SPEEDS, SCROLL_SPEEDS }
  from './DesktopSettings';
import { DesktopDisplay } from './DesktopDisplays';

enum ToolsPage {
  Main, More, Display, Touchpad, Help, About
}

@Component
export struct DesktopTools {
  @Prop @Watch('onOpenChanged') open: boolean = false;
  @Prop taskbarAvailable: boolean = false;
  @Prop touchpad: boolean = false;
  @Prop nativeTouch: boolean = false;
  @Prop keepScreenOn: boolean = false;
  @Prop pointerSpeed: number = 100;
  @Prop scrollSpeed: number = DEFAULT_SCROLL_SPEED;
  @Prop pointerSize: number = 15;
  @Prop displayScale: number = 100;
  @Prop displays: DesktopDisplay[] = [];
  @Prop activeDisplay: number = -1;
  @Prop version: string = '';
  @State private page: ToolsPage = ToolsPage.Main;
  onOpen: (open: boolean) => void = () => {};
  onTouchpad: () => void = () => {};
  onNativeTouch: () => void = () => {};
  onKeyboard: () => void = () => {};
  onScreenKeys: () => void = () => {};
  onKeepScreenOn: () => void = () => {};
  onSetting: (setting: DesktopSetting, value: number) => void = () => {};
  onDisplay: (id: number) => void = () => {};
  onWindowsKey: () => void = () => {};
  onReinstall: () => void = () => {};
  onStop: () => void = () => {};

  private close(): void {
    this.page = ToolsPage.Main;
    this.onOpen(false);
  }

  private onOpenChanged(): void {
    if (!this.open) this.page = ToolsPage.Main;
  }

  private title(): ResourceStr {
    switch (this.page) {
      case ToolsPage.More: return $r('app.string.more');
      case ToolsPage.Display: return $r('app.string.desktop_display');
      case ToolsPage.Touchpad: return $r('app.string.touchpad_settings');
      case ToolsPage.Help: return $r('app.string.desktop_help');
      case ToolsPage.About: return $r('app.string.desktop_about');
      default: return $r('app.string.app_name');
    }
  }

  private optionText(value: ResourceStr): string {
    return typeof value === 'string' ? value :
      this.getUIContext().getHostContext()?.resourceManager.getStringSync(value.id) ?? '';
  }

  @Builder
  private Tile(label: ResourceStr, icon: string, color: string, action: () => void, dismiss: boolean = true) {
    Button({ type: ButtonType.Normal }) {
      Row({ space: 12 }) {
        Text(icon).fontSize(19).textAlign(TextAlign.Center).fontColor('#FFFFFF')
          .width(36).height(36).borderRadius(8).backgroundColor(color);
        Text(label).fontSize(15).fontColor($r('app.color.workspace_ink')).layoutWeight(1);
      }.width('100%');
    }.width('100%').height(46).padding({ left: 6, right: 6 }).backgroundColor(Color.Transparent).focusable(false)
      .onClick(() => {
        if (dismiss) this.close();
        action();
      });
  }

  @Builder
  private Choose(label: ResourceStr, options: SelectOption[], index: number, change: (index: number) => void) {
    Column({ space: 6 }) {
      Text(label).fontSize(14).fontColor($r('app.color.workspace_ink'));
      Select(options).width('100%').selected(index).value(this.optionText(options[index].value))
        .accessibilityText(this.optionText(label))
        .onSelect(change);
    }.width('100%').alignItems(HorizontalAlign.Start).padding(6);
  }

  build() {
    if (this.open) {
      Stack({ alignContent: Alignment.Start }) {
        Column().width('100%').height('100%').onClick(() => this.close());
        Scroll() {
          Column({ space: 2 }) {
            Row() {
              Text(this.title())
                .fontSize(16).fontWeight(FontWeight.Medium).fontColor($r('app.color.workspace_ink')).layoutWeight(1);
              Button('×', { type: ButtonType.Normal }).fontSize(23).fontColor($r('app.color.workspace_ink'))
                .width(32).height(32).backgroundColor(Color.Transparent).focusable(false)
                .accessibilityText($r('app.string.close_menu')).onClick(() => this.close());
            }.padding({ left: 6 }).width('100%');
            if (this.page === ToolsPage.More) {
              this.Tile(this.nativeTouch ? $r('app.string.native_touch_off') : $r('app.string.native_touch_on'),
                '☝', '#0067C0', this.onNativeTouch);
              this.Tile($r('app.string.touchpad_settings'), '▱', '#7A4FD0', () => this.page = ToolsPage.Touchpad, false);
              this.Tile($r('app.string.screen_keys'), '⌨', '#0067C0', this.onScreenKeys);
              this.Tile($r('app.string.desktop_help'), '?', '#0E7490', () => this.page = ToolsPage.Help, false);
              this.Tile($r('app.string.desktop_about'), 'i', '#4656A1', () => this.page = ToolsPage.About, false);
              this.Tile($r('app.string.install_again'), '↻', '#0E7490', this.onReinstall);
            } else if (this.page === ToolsPage.Touchpad) {
              this.Choose($r('app.string.touchpad_pointer_speed'), POINTER_SPEEDS.map((value: number): SelectOption =>
                ({ value: value + '%' })), POINTER_SPEEDS.indexOf(this.pointerSpeed),
                (index: number) => this.onSetting(DesktopSetting.PointerSpeed, POINTER_SPEEDS[index]));
              this.Choose($r('app.string.touchpad_scroll_speed'), SCROLL_SPEEDS.map((value: number): SelectOption =>
                ({ value: value + '%' })), SCROLL_SPEEDS.indexOf(this.scrollSpeed),
                (index: number) => this.onSetting(DesktopSetting.ScrollSpeed, SCROLL_SPEEDS[index]));
              this.Choose($r('app.string.touchpad_pointer_size'), [{ value: $r('app.string.pointer_small') },
                { value: $r('app.string.pointer_medium') }, { value: $r('app.string.pointer_large') }],
                POINTER_SIZES.indexOf(this.pointerSize),
                (index: number) => this.onSetting(DesktopSetting.PointerSize, POINTER_SIZES[index]));
            } else if (this.page === ToolsPage.Display) {
              if (this.displays.length > 1) {
                this.Choose($r('app.string.desktop_output'), this.displays.map((screen: DesktopDisplay): SelectOption =>
                  ({ value: screen.label })),
                  Math.max(0, this.displays.findIndex((screen: DesktopDisplay) => screen.id === this.activeDisplay)),
                  (index: number) => { this.close(); this.onDisplay(this.displays[index].id); });
              }
              this.Choose($r('app.string.render_resolution'), DISPLAY_SCALES.map((value: number): SelectOption =>
                ({ value: value === 100 ? $r('app.string.render_native') : value + '%' })),
                DISPLAY_SCALES.indexOf(this.displayScale),
                (index: number) => this.onSetting(DesktopSetting.DisplayScale, DISPLAY_SCALES[index]));
            } else if (this.page === ToolsPage.Help) {
              Text($r('app.string.desktop_help_input')).fontSize(14).padding(6).fontColor($r('app.color.workspace_ink'));
              Text($r('app.string.desktop_help_files')).fontSize(14).padding(6).fontColor($r('app.color.workspace_ink'));
            } else if (this.page === ToolsPage.About) {
              Text(this.version ? $r('app.string.desktop_version', this.version) : $r('app.string.app_name'))
                .fontSize(14).padding(6).fontColor($r('app.color.workspace_ink'));
            } else {
              this.Tile($r('app.string.desktop_keyboard'), '⌨', '#0067C0', this.onKeyboard);
              this.Tile(this.touchpad ? $r('app.string.touchscreen') : $r('app.string.touchpad'),
                '▱', '#7A4FD0', this.onTouchpad);
              this.Tile($r('app.string.windows_key'), '⊞', '#0F7B4F', this.onWindowsKey);
              this.Tile($r('app.string.desktop_display'), '▣', '#C2410C', () => this.page = ToolsPage.Display, false);
              this.Tile($r('app.string.keep_screen_on'), this.keepScreenOn ? '✓' : '☀', '#B7791F', this.onKeepScreenOn, false);
              this.Tile($r('app.string.stop_windows'), '⏻', '#4656A1', this.onStop);
              Divider().color($r('app.color.workspace_line')).margin({ top: 6, bottom: 3 });
              Button($r('app.string.more'), { type: ButtonType.Normal }).width('100%').height(40)
                .backgroundColor(Color.Transparent).fontColor($r('app.color.workspace_ink')).focusable(false)
                .onClick(() => this.page = ToolsPage.More);
            }
            if (this.page !== ToolsPage.Main) {
              Button($r('app.string.back'), { type: ButtonType.Normal }).width('100%').height(40)
                .backgroundColor(Color.Transparent).fontColor($r('app.color.workspace_ink')).focusable(false)
                .onClick(() => this.page = this.page === ToolsPage.More || this.page === ToolsPage.Display ?
                  ToolsPage.Main : ToolsPage.More);
            }
          }.width('100%').padding(8);
        }.width('82%').constraintSize({ maxWidth: 330, maxHeight: '92%' })
          .margin({ left: 24 }).borderRadius(12).border({ width: 1, color: $r('app.color.workspace_line') })
          .backgroundColor($r('app.color.workspace_surface')).clip(true).id('desktop-tools');
      }.width('100%').height('100%');
    } else if (!this.taskbarAvailable) {
      Button('›', { type: ButtonType.Normal }).fontSize(20).fontColor($r('app.color.workspace_ink'))
        .width(24).height(54).borderRadius({ topRight: 9, bottomRight: 9 })
        .border({ width: 1, color: $r('app.color.workspace_line') }).backgroundColor($r('app.color.workspace_surface'))
        .id('desktop-menu-handle').focusable(false).accessibilityText($r('app.string.desktop_menu'))
        .onClick(() => {
          this.page = ToolsPage.Main;
          this.onOpen(true);
        });
    }
  }
}
