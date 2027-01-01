@Component
export struct DesktopTools {
  @Prop open: boolean = false;
  @Prop touchpad: boolean = false;
  onOpen: (open: boolean) => void = () => {};
  onTouchpad: () => void = () => {};
  onStop: () => void = () => {};

  build() {
    Column({ space: 4 }) {
      Button('⋯', { type: ButtonType.Circle }).fontSize(22)
        .width(44).height(44).id('desktop-tools').focusable(false)
        .accessibilityText($r('app.string.desktop_menu')).onClick(() => this.onOpen(!this.open));
      if (this.open) {
        Column({ space: 4 }) {
          Button(this.touchpad ? $r('app.string.touchscreen') : $r('app.string.touchpad'))
            .id('desktop-trackpad').width('100%').focusable(false).onClick(() => {
              this.onOpen(false);
              this.onTouchpad();
            });
          Button($r('app.string.stop_windows')).id('desktop-stop').width('100%').focusable(false).onClick(() => {
            this.onOpen(false);
            this.onStop();
          });
        }.width(216).padding(8).borderRadius(12).backgroundColor($r('app.color.workspace_surface'));
      }
    }.alignItems(HorizontalAlign.End).padding(8).hitTestBehavior(HitTestMode.BLOCK_HIERARCHY);
  }
}
