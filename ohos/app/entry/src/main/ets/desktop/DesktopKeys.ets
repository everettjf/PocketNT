interface ScreenModifier {
  label: string;
  code: number;
}

const MODIFIERS: ScreenModifier[] = [
  { label: 'Ctrl', code: 0xA2 }, { label: 'Alt', code: 0xA4 }, { label: 'Shift', code: 0xA0 }
];
const FUNCTION_KEYS: number[] = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12];

@Component
export struct DesktopKeys {
  @State private modifiers: number[] = [];
  @State private functions: boolean = false;
  onKey: (key: number, modifiers: number[]) => void = () => {};
  onClose: () => void = () => {};

  @Builder
  private Key(label: ResourceStr, action: () => void, active: boolean = false) {
    Button(label).type(ButtonType.Normal).height(40).padding({ left: 9, right: 9 }).borderRadius(6)
      .fontColor(active ? $r('app.color.workspace_on_accent') : $r('app.color.workspace_ink'))
      .backgroundColor(active ? $r('app.color.workspace_accent') : $r('app.color.workspace_control'))
      .focusable(false).onClick(action);
  }

  private press(code: number): void {
    this.onKey(code, this.modifiers);
    this.modifiers = [];
  }

  build() {
    Scroll() {
      Row({ space: 4 }) {
        ForEach(MODIFIERS, (modifier: ScreenModifier) => {
          this.Key(modifier.label, () => {
            this.modifiers = this.modifiers.includes(modifier.code) ?
              this.modifiers.filter((code: number) => code !== modifier.code) : [...this.modifiers, modifier.code];
          }, this.modifiers.includes(modifier.code));
        }, (modifier: ScreenModifier) => modifier.label);
        this.Key('F1–F12', () => this.functions = !this.functions, this.functions);
        if (this.functions) {
          ForEach(FUNCTION_KEYS, (number: number) => {
            this.Key('F' + number, () => this.press(0x6F + number));
          }, (number: number) => number.toString());
        } else {
          this.Key('Esc', () => this.press(0x1B));
          this.Key('Tab', () => this.press(0x09));
          this.Key('←', () => this.press(0x25));
          this.Key('↑', () => this.press(0x26));
          this.Key('→', () => this.press(0x27));
          this.Key('↓', () => this.press(0x28));
          this.Key('Enter', () => this.press(0x0D));
        }
        this.Key($r('app.string.screen_keys_close'), this.onClose);
      }.padding(6);
    }.scrollable(ScrollDirection.Horizontal).scrollBar(BarState.Off).hitTestBehavior(HitTestMode.BLOCK_HIERARCHY)
      .constraintSize({ maxWidth: '95%' }).borderRadius(10).backgroundColor($r('app.color.workspace_surface'));
  }
}
