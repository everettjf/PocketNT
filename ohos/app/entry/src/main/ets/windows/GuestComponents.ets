import { common } from '@kit.AbilityKit';
import { fileIo as fs } from '@kit.CoreFileKit';
import nt from 'libpnt_ohos.so';

const GRAPHICS_SETTINGS: string = '/gpu.experimental';

export enum GraphicsMode {
  Automatic = -1,
  Off = 0,
  On = 1,
  Compatible = 2
}

export function graphicsPreference(home: string): GraphicsMode {
  try {
    const setting = fs.readTextSync(home + GRAPHICS_SETTINGS, { length: 1 });
    if (setting === '0') return GraphicsMode.Off;
    if (setting === '1') return GraphicsMode.On;
    if (setting === '2') return GraphicsMode.Compatible;
  } catch (error) {
    // No saved preference on a new installation.
  }
  return GraphicsMode.Automatic;
}

export async function resolveGraphics(home: string, preference: GraphicsMode): Promise<GraphicsMode> {
  if (preference !== GraphicsMode.Automatic) {
    return preference;
  }
  let support = nt.probeGraphics(home);
  while (support < 0) {
    await new Promise<void>((resolve: () => void) => setTimeout(resolve, 50));
    support = nt.probeGraphics(home);
  }
  if (support === 2) return GraphicsMode.Compatible;
  return support === 1 ? GraphicsMode.On : GraphicsMode.Off;
}

async function replaceFile(path: string, content: ArrayBuffer | string): Promise<void> {
  const temporary = path + '.new';
  try {
    const file = await fs.open(temporary, fs.OpenMode.WRITE_ONLY | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
    try {
      const length = typeof content === 'string' ? content.length : content.byteLength;
      if (await fs.write(file.fd, content) !== length) {
        throw new Error('Incomplete file write');
      }
    } finally {
      await fs.close(file);
    }
    await fs.rename(temporary, path);
  } finally {
    await fs.unlink(temporary).catch(() => {});
  }
}

export async function saveGraphicsSetting(home: string, enabled: boolean): Promise<void> {
  await replaceFile(home + GRAPHICS_SETTINGS, enabled ? '1\n' : '0\n');
}

async function guestComponentMatches(path: string, bytes: Uint8Array): Promise<boolean> {
  try {
    const file = await fs.open(path, fs.OpenMode.READ_ONLY | fs.OpenMode.NOFOLLOW | fs.OpenMode.NONBLOCK);
    try {
      const info = await fs.stat(file.fd);
      if (!info.isFile() || info.size !== bytes.byteLength) return false;
      const current = new Uint8Array(bytes.byteLength);
      if (await fs.read(file.fd, current.buffer) !== current.byteLength) return false;
      for (let i = 0; i < current.byteLength; i++) {
        if (current[i] !== bytes[i]) return false;
      }
      return true;
    } finally {
      await fs.close(file);
    }
  } catch (error) {
    return false;
  }
}

export function hasWow64(root: string): boolean {
  try {
    return fs.lstatSync(root + '/Windows/SysWOW64/ntdll.dll').isFile() &&
      fs.lstatSync(root + '/Windows/System32/xtajit.dll').isFile();
  } catch (error) {
    return false;
  }
}

async function installGuestComponent(context: common.Context, directory: string, filename: string,
  destination: string = filename): Promise<void> {
  const bytes = await context.resourceManager.getRawFileContent(filename);
  const path = directory + '/' + destination;
  if (await guestComponentMatches(path, bytes)) return;
  await replaceFile(path, bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength));
}

async function installLibrary(context: common.Context, system32: string, syswow64: string, name: string): Promise<void> {
  await installGuestComponent(context, system32, name + '.dll');
  await installGuestComponent(context, system32, name + '64.dll');
  if (syswow64) await installGuestComponent(context, syswow64, name + '32.dll', name + '.dll');
}

export async function installSystemComponents(context: common.Context, system32: string, syswow64: string): Promise<void> {
  await installGuestComponent(context, system32, 'pntshell.exe');
  if (syswow64) await installGuestComponent(context, syswow64, 'pntshell.exe');
  await installLibrary(context, system32, syswow64, 'pntaudio');
  await installLibrary(context, system32, syswow64, 'pntcapture');
  await installLibrary(context, system32, syswow64, 'pntsxs');
  await installLibrary(context, system32, syswow64, 'pntui');
  // The system OpenGL ICD also works with WARP when the hardware adapter is off.
  await installLibrary(context, system32, syswow64, 'pntgl');
}

export async function installGraphicsDrivers(context: common.Context, system32: string, syswow64: string): Promise<void> {
  await installLibrary(context, system32, syswow64, 'pntd3d');
  await installLibrary(context, system32, syswow64, 'pntvk');
  await installGuestComponent(context, system32, 'pntvk.json');
  if (syswow64) await installGuestComponent(context, syswow64, 'pntvk.json');
}
