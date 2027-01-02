enum ContactPhase {
  Down, Held, Up
}

interface Contact {
  x: number;
  y: number;
  phase: ContactPhase;
}

// The PocketNT touch protocol sends one frame with the stable ID and phase of each contact.
export class DesktopTouchScreen {
  private contacts: Map<number, Contact> = new Map();
  private send: (frame: number[]) => boolean;

  constructor(send: (frame: number[]) => boolean) {
    this.send = send;
  }

  touch(event: TouchEvent, width: number, height: number): void {
    for (const point of event.touches) this.move(point, width, height);
    for (const point of event.changedTouches) {
      if (event.type === TouchType.Down && !this.contacts.has(point.id) && this.contacts.size < 10) {
        this.contacts.set(point.id, { x: 0, y: 0, phase: ContactPhase.Down });
      }
      this.move(point, width, height);
      if (event.type === TouchType.Up) this.end(point.id);
    }
    this.flush();
  }

  private move(point: TouchObject, width: number, height: number): void {
    const contact = this.contacts.get(point.id);
    if (!contact || contact.phase === ContactPhase.Up) return;
    contact.x = Math.round(10000 * Math.min(1, Math.max(0, point.x / width)));
    contact.y = Math.round(10000 * Math.min(1, Math.max(0, point.y / height)));
  }

  private end(id: number): void {
    const contact = this.contacts.get(id);
    if (contact?.phase === ContactPhase.Down) this.contacts.delete(id);
    else if (contact) contact.phase = ContactPhase.Up;
  }

  cancel(): void {
    for (const id of this.contacts.keys()) this.end(id);
    this.flush();
  }

  disconnect(): void {
    this.contacts.clear();
  }

  retry(): boolean {
    for (const contact of this.contacts.values()) {
      if (contact.phase !== ContactPhase.Held) return this.flush();
    }
    return true;
  }

  private flush(): boolean {
    if (!this.contacts.size) return true;
    const frame: number[] = [];
    this.contacts.forEach((contact: Contact, id: number) => frame.push(id, contact.x, contact.y, contact.phase));
    if (!this.send(frame)) return false;
    this.contacts.forEach((contact: Contact, id: number) => {
      if (contact.phase === ContactPhase.Up) this.contacts.delete(id);
      else contact.phase = ContactPhase.Held;
    });
    return true;
  }
}
