// The engine's mouse capture (high-precision mode), on the browser main thread. The page hook takes the lock on a
// click only while the game wants the mouse; ueWebPageWanted covers a call made before the hook exists.

/** The parts of the engine's Module this call reads and writes. */
export interface CaptureModule {
  ueWebPage?: { wanted: boolean; lock(): void };
  ueWebPageWanted?: boolean;
}

export interface CaptureDocument {
  readonly pointerLockElement: object | null;
  exitPointerLock(): void;
}

/** Enabling also tries the lock now; disabling releases a lock that is held. */
export function setPointerCapture(module: CaptureModule, doc: CaptureDocument, enable: boolean): void {
  module.ueWebPageWanted = enable;
  const page = module.ueWebPage;
  if (page) page.wanted = enable;
  if (enable) {
    page?.lock();
  } else if (doc.pointerLockElement) {
    doc.exitPointerLock();
  }
}
