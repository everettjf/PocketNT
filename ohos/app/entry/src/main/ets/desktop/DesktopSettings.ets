import { preferences } from '@kit.ArkData';

export const POINTER_SPEEDS: number[] = [50, 75, 100, 125, 150];
export const SCROLL_SPEEDS: number[] = [50, 75, 100, 125, 150];
export const DEFAULT_SCROLL_SPEED: number = 75;
export const POINTER_SIZES: number[] = [11, 15, 22];
export const DISPLAY_SCALES: number[] = [100, 75, 50];

export enum DesktopSetting {
  KeepScreenOn = 'keepScreenOn',
  NativeTouch = 'nativeTouch',
  PointerSpeed = 'touchpadPointerSpeed',
  ScrollSpeed = 'touchpadScrollSpeed',
  PointerSize = 'touchpadPointerSize',
  DisplayScale = 'displayScale'
}

export function selectedDesktopOption(store: preferences.Preferences, setting: DesktopSetting,
  options: number[], fallback: number): number {
  const value = store.getSync(setting, fallback);
  return typeof value === 'number' && options.includes(value) ? value : fallback;
}
