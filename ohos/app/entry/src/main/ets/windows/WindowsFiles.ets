import { common } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { fileIo as fs, fileShare, fileUri, picker } from '@kit.CoreFileKit';

const SHARE_KEY: string = 'sharedFolder';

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

export function supportsSharedFolder(): boolean {
  return canIUse('SystemCapability.FileManagement.UserFileService.FolderSelection') &&
    canIUse('SystemCapability.FileManagement.AppFileService.FolderAuthorization');
}

function folderPolicy(uri: string): fileShare.PolicyInfo[] {
  return [{ uri: uri, operationMode: fileShare.OperationMode.READ_MODE | fileShare.OperationMode.WRITE_MODE }];
}

export async function sharedFolder(context: common.Context): Promise<string> {
  const settings = await preferences.getPreferences(context, 'desktop');
  return (await settings.get(SHARE_KEY, '')) as string;
}

export function sharedFolderName(uri: string): string {
  return uri ? new fileUri.FileUri(uri).name : '';
}

export async function sharedFolderPath(uri: string): Promise<string> {
  if (!uri || !supportsSharedFolder()) return '';
  await fileShare.activatePermission(folderPolicy(uri));
  const path = drivePath(new fileUri.FileUri(uri).path);
  return path && (await fs.lstat(path)).isDirectory() ? path : '';
}

export async function changeSharedFolder(context: common.UIAbilityContext, remove: boolean): Promise<string> {
  const settings = await preferences.getPreferences(context, 'desktop');
  const previous = (await settings.get(SHARE_KEY, '')) as string;
  let next = '';
  if (!remove) {
    const options = new picker.DocumentSelectOptions();
    options.selectMode = picker.DocumentSelectMode.FOLDER;
    options.maxSelectNumber = 1;
    const picked = await new picker.DocumentViewPicker(context).select(options);
    if (!picked.length) return previous;
    const selection = new fileUri.FileUri(picked[0]);
    if (selection.isRemoteUri() || !drivePath(selection.path)) throw new Error('Select a local folder');
    next = picked[0];
  }

  const granted = next !== '' && !(await fileShare.checkPersistentPermission(folderPolicy(next)))[0];
  if (granted) await fileShare.persistPermission(folderPolicy(next));
  try {
    if (next && !(await sharedFolderPath(next))) throw new Error('The shared folder is unavailable');
    await settings.put(SHARE_KEY, next);
    await settings.flush();
  } catch (error) {
    if (granted) await fileShare.revokePermission(folderPolicy(next)).catch(() => {});
    await settings.put(SHARE_KEY, previous).catch(() => {});
    throw new Error('Could not save the shared folder');
  }
  if (previous && previous !== next) {
    await fileShare.revokePermission(folderPolicy(previous)).catch(() => {
      console.warn('Could not revoke the previous shared folder grant');
    });
  }
  return next;
}
