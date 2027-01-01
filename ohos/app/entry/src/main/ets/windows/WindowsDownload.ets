import { common } from '@kit.AbilityKit';
import { BusinessError, request } from '@kit.BasicServicesKit';
import { fileIo as fs, hash, statfs } from '@kit.CoreFileKit';

import { WINDOWS_VERSION, WindowsImage } from './WindowsCatalog';

const TASK_NOT_FOUND: number = 21900006;

export enum ImageDownloadState {
  Idle, Waiting, Downloading, Paused, Interrupted, Checking, Ready, Invalid
}

export class ImageDownloadProgress {
  readonly state: ImageDownloadState;
  readonly bytes: number;

  constructor(state: ImageDownloadState, bytes: number = 0) {
    this.state = state;
    this.bytes = bytes;
  }
}

export class WindowsDownload {
  readonly image: string;
  private readonly context: common.UIAbilityContext;
  private readonly directory: string;
  private readonly partial: string;
  private readonly choice: WindowsImage;
  private taskId: string = '';

  constructor(context: common.UIAbilityContext, directory: string, choice: WindowsImage) {
    this.context = context;
    this.directory = directory;
    this.choice = choice;
    this.image = directory + '/' + choice.filename;
    this.partial = this.image + '.part';
  }

  async restore(): Promise<void> {
    const ids = await request.agent.search({ after: 0, action: request.agent.Action.DOWNLOAD,
      mode: request.agent.Mode.BACKGROUND });
    for (const id of ids) {
      const info = await this.taskInfo(id);
      if (info?.description === this.choice.filename) {
        this.taskId = id;
        return;
      }
    }
  }

  async progress(): Promise<ImageDownloadProgress> {
    if (await fs.access(this.image)) return new ImageDownloadProgress(ImageDownloadState.Ready, this.choice.size);
    const state = (await this.taskInfo())?.progress.state;
    const bytes = await this.partialSize();
    if (state === request.agent.State.RUNNING) return new ImageDownloadProgress(ImageDownloadState.Downloading, bytes);
    if (state === request.agent.State.WAITING || state === request.agent.State.RETRYING) {
      return new ImageDownloadProgress(ImageDownloadState.Waiting, bytes);
    }
    if (state === request.agent.State.COMPLETED || bytes === this.choice.size) {
      return new ImageDownloadProgress(ImageDownloadState.Checking, bytes);
    }
    if (state === request.agent.State.PAUSED) return new ImageDownloadProgress(ImageDownloadState.Paused, bytes);
    if (state !== undefined || bytes > 0) return new ImageDownloadProgress(ImageDownloadState.Interrupted, bytes);
    return new ImageDownloadProgress(ImageDownloadState.Idle);
  }

  async start(): Promise<boolean> {
    const progress = await this.progress();
    if (progress.state === ImageDownloadState.Ready || progress.state === ImageDownloadState.Checking ||
      progress.state === ImageDownloadState.Waiting || progress.state === ImageDownloadState.Downloading) return true;
    const info = await this.taskInfo();
    if (await statfs.getFreeSize(this.directory) < this.choice.size - (info ? progress.bytes : 0)) return false;
    if (info) {
      const task = await request.agent.getTask(this.context, this.taskId);
      if (info.progress.state === request.agent.State.PAUSED) await task.resume();
      else await task.start();
      return true;
    }
    await this.unlink(this.partial);
    const task = await request.agent.create(this.context, {
      action: request.agent.Action.DOWNLOAD,
      mode: request.agent.Mode.BACKGROUND,
      title: 'Windows 11 ' + WINDOWS_VERSION + ' · ' + this.choice.name,
      description: this.choice.filename,
      url: this.choice.url,
      saveas: this.partial,
      headers: { 'Accept-Encoding': 'identity' },
      metered: false,
      retry: true
    });
    this.taskId = task.tid;
    await task.start();
    return true;
  }

  async pause(): Promise<void> {
    await (await request.agent.getTask(this.context, this.taskId)).pause();
  }

  async verify(): Promise<ImageDownloadProgress> {
    if (await this.partialSize() !== this.choice.size ||
      (await hash.hash(this.partial, 'sha256')).toLowerCase() !== this.choice.sha256) {
      await this.discard();
      return new ImageDownloadProgress(ImageDownloadState.Invalid);
    }
    await fs.rename(this.partial, this.image);
    await this.removeTask();
    return new ImageDownloadProgress(ImageDownloadState.Ready, this.choice.size);
  }

  async discard(): Promise<void> {
    await this.removeTask();
    await this.unlink(this.partial);
    await this.unlink(this.image);
  }

  private async taskInfo(id: string = this.taskId): Promise<request.agent.TaskInfo | undefined> {
    if (!id) return undefined;
    try {
      return await request.agent.show(id);
    } catch (error) {
      if ((error as BusinessError).code !== TASK_NOT_FOUND) throw new Error((error as BusinessError).message);
      return undefined;
    }
  }

  private async removeTask(): Promise<void> {
    if (!this.taskId) return;
    try {
      await request.agent.remove(this.taskId);
    } catch (error) {
      if ((error as BusinessError).code !== TASK_NOT_FOUND) throw new Error((error as BusinessError).message);
    }
    this.taskId = '';
  }

  private async partialSize(): Promise<number> {
    if (!await fs.access(this.partial)) return 0;
    return (await fs.stat(this.partial)).size;
  }

  private async unlink(path: string): Promise<void> {
    if (await fs.access(path)) await fs.unlink(path);
  }
}
