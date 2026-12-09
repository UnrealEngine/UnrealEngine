// The calls the engine's C++ makes into the page: the page sets Module.ueEngineCalls before the engine starts, and
// each EM_JS forwards to one entry.
import { setPointerCapture, type CaptureDocument, type CaptureModule } from "./pointer-capture.ts";

export interface EngineCalls {
  setPointerCapture(enable: boolean): void;
}

export function makeEngineCalls(module: CaptureModule, doc: CaptureDocument): EngineCalls {
  return {
    setPointerCapture: (enable) => {
      setPointerCapture(module, doc, enable);
    },
  };
}
