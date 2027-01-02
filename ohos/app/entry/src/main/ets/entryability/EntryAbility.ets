import { AbilityConstant, UIAbility, Want } from '@kit.AbilityKit';
import { window } from '@kit.ArkUI';
import { deviceInfo } from '@kit.BasicServicesKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { fileIo as fs } from '@kit.CoreFileKit';
import nt from 'libpnt_ohos.so';

// Only the guest test HAP consumes requests in the app's PocketNT files directory.
const TEST_REQUEST = 'pntTestFile';
const TEST_START = 'pntGuestTests';

export default class EntryAbility extends UIAbility {
  private runTest(want: Want): void {
    if (nt.runTest === undefined) return;
    const name = want.parameters?.[TEST_REQUEST];
    if (typeof name !== 'string' || !/^pnt-[0-9]+-[0-9]+\.request$/.test(name)) return;
    const home = this.context.filesDir + '/pocketnt';
    const path = `${home}/${name}`;
    let request = '';
    try {
      request = fs.readTextSync(path);
      fs.unlinkSync(path);
    } catch (error) {
      return;
    }
    const lines = request.split('\n');
    const id = name.substring(0, name.length - '.request'.length);
    const error = nt.runTest(home, id, lines[0] ?? '', lines[1] ?? '', lines[2] ?? '');
    if (error) hilog.error(0, 'PntOhos', `guest test ${id}: ${error}`);
  }

  onCreate(want: Want): void {
    if (deviceInfo.deviceType === 'phone') nt.enablePhoneWorkers();
    if (nt.runTest !== undefined && (want.parameters?.[TEST_START] === '1' || typeof want.parameters?.[TEST_REQUEST] === 'string')) {
      AppStorage.setOrCreate('pocketntGuestTests', true);
    }
    this.runTest(want);
  }

  onNewWant(want: Want, _launchParams: AbilityConstant.LaunchParam): void {
    this.runTest(want);
  }

  onForeground(): void {
    AppStorage.setOrCreate('pocketntForeground', true);
    AppStorage.setOrCreate('pocketntForegroundEpoch', (AppStorage.get<number>('pocketntForegroundEpoch') ?? 0) + 1);
  }

  onBackground(): void {
    AppStorage.setOrCreate('pocketntForeground', false);
  }

  onWindowStageCreate(stage: window.WindowStage): void {
    void stage.loadContent('pages/Index').catch(() => {
      hilog.error(0, 'PntOhos', 'Could not load the main page');
    });
  }
}
