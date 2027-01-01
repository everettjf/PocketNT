@Component
export struct DesktopTools {
  @Prop open: boolean = false;
  @Prop taskbarAvailable: boolean = false;
  @Prop touchpad: boolean = false;
  @State private more: boolean = false;
  onOpen: (open: boolean) => void = () => {};
  onTouchpad: () => void = () => {};
  onKeyboard: () => void = () => {};
  onWindowsKey: () => void = () => {};
  onReinstall: () => void = () => {};
  onStop: () => void = () => {};

  private close(): void {
    this.more = false;
    this.onOpen(false);
  }

  @Builder
  private Tile(label: ResourceStr, icon: string, color: string, action: () => void) {
    Button({ type: ButtonType.Normal }) {
      Row({ space: 12 }) {
        Text(icon).fontSize(19).textAlign(TextAlign.Center).fontColor('#FFFFFF')
          .width(36).height(36).borderRadius(8).backgroundColor(color);
        Text(label).fontSize(15).fontColor($r('app.color.workspace_ink')).layoutWeight(1);
      }.width('100%');
    }.width('100%').height(46).padding({ left: 6, right: 6 }).backgroundColor(Color.Transparent).focusable(false)
      .onClick(() => {
        this.close();
        action();
      });
  }

  build() {
    if (this.open) {
      Stack({ alignContent: Alignment.Start }) {
        Column().width('100%').height('100%').onClick(() => this.close());
        Scroll() {
          Column({ space: 2 }) {
            Row() {
              Text(this.more ? $r('app.string.more') : $r('app.string.app_name'))
                .fontSize(16).fontWeight(FontWeight.Medium).fontColor($r('app.color.workspace_ink')).layoutWeight(1);
              Button('×', { type: ButtonType.Normal }).fontSize(23).fontColor($r('app.color.workspace_ink'))
                .width(32).height(32).backgroundColor(Color.Transparent).focusable(false)
                .accessibilityText($r('app.string.close_menu')).onClick(() => this.close());
            }.padding({ left: 6 }).width('100%');
            if (this.more) {
              this.Tile($r('app.string.install_again'), '↻', '#0E7490', this.onReinstall);
              Button($r('app.string.back'), { type: ButtonType.Normal }).width('100%').height(40)
                .backgroundColor(Color.Transparent).fontColor($r('app.color.workspace_ink'))
                .focusable(false).onClick(() => this.more = false);
            } else {
              this.Tile($r('app.string.desktop_keyboard'), '⌨', '#0067C0', this.onKeyboard);
              this.Tile(this.touchpad ? $r('app.string.touchscreen') : $r('app.string.touchpad'),
                '▱', '#7A4FD0', this.onTouchpad);
              this.Tile($r('app.string.windows_key'), '⊞', '#0F7B4F', this.onWindowsKey);
              this.Tile($r('app.string.stop_windows'), '⏻', '#4656A1', this.onStop);
              Divider().color($r('app.color.workspace_line')).margin({ top: 6, bottom: 3 });
              Button($r('app.string.more'), { type: ButtonType.Normal }).width('100%').height(40)
                .backgroundColor(Color.Transparent).fontColor($r('app.color.workspace_ink')).focusable(false)
                .onClick(() => this.more = true);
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
          this.more = false;
          this.onOpen(true);
        });
    }
  }
}
