import { common } from '@kit.AbilityKit';
import { fileIo as fs, fileUri, picker } from '@kit.CoreFileKit';

function drivePath(path: string): string {
  return path.startsWith('/') && path !== '/' && !/[=\r\n\x00]/.test(path) ? path.replace(/\/+$/, '') : '';
}

export async function appDownload(context: common.UIAbilityContext): Promise<string> {
  const picked = await new picker.DocumentViewPicker(context).save({ pickerMode: picker.DocumentPickerMode.DOWNLOAD });
  if (!picked.length) {
    return '';
  }
  const path = drivePath(new fileUri.FileUri(picked[0]).path);
  return path && (await fs.lstat(path)).isDirectory() ? path : '';
}
