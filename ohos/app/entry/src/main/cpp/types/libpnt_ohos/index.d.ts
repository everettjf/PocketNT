export const install: (fd: number, home: string, edition: string, addX86?: boolean, reinstall?: boolean) => string;
export const inspectImage: (fd: number, home: string) => string;
// Available in the guest test HAP.
export const runTest: ((home: string, id: string, action: string, name: string, settings: string) => string) | undefined;
export const enablePhoneWorkers: () => void;
export const root: (home: string) => string;
// The first call starts a native child. Results are pending (-1), software (0),
// or hardware graphics (1).
export const probeGraphics: (home: string) => number;
export const start: (home: string, timezone: string, downloads: string, shared: string, dpi: number, graphicsMode: number) => string;
export const stop: () => void;
export const poll: () => number;
export const desktopReady: () => boolean;
export const taskbarMenuButton: () => number;
export const takeMenuRequest: () => boolean;
export const presentFrame: () => boolean;
export const onFrameAvailable: (callback?: () => void) => void;
export const setDesktopVisible: (visible: boolean) => void;
export const setPowerState: (state: number) => boolean;
export const setSurface: (id: string) => void;
export const resizeDesktop: (width: number, height: number) => void;
export const launch: (program: string, argument?: string) => boolean;
export const pointer: (x: number, y: number, buttons: number) => void;
export const setTouchScreen: (enabled: boolean) => boolean;
export const touchFrame: (contacts: number[]) => boolean;
export const setBrightnessStatus: (percent: number, overridden: boolean, available: boolean) => void;
export const takeBrightnessRequest: () => number;
export const refreshSharedDrive: (home: string, authorizedPath: string) => boolean;
export const text: (value: string) => void;
export const textFocus: () => string;
export const imeEdit: (focus: string, action: string, value: string) => void;
export const requestClipboard: (text?: string, revision?: number) => Promise<string>;
export const clipboardRevision: () => number;
export const key: (value: number, down?: boolean) => void;
export function gamepad(slot: number): boolean;
export function gamepad(slot: number, buttons: number, leftTrigger: number, rightTrigger: number,
  leftX: number, leftY: number, rightX: number, rightY: number): boolean;
export const wheel: (vertical: number, horizontal: number) => void;
