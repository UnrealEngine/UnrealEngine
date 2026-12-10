// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @ts-check
// A pthread's uncaught exception reaches the page without its stack, so each Worker sends it as one UE_CRASH_STACK line.
// The page reads the line in page/engine-events.ts (crashStackIsFatal) and keeps the stack in page/crash-report.ts.

addToLibrary({
  $ueCrashStackHook__postset: 'ueCrashStackHook();',
  $ueCrashStackHook: () => {
    // V8 keeps 10 frames by default, too few for the engine's frames under the crash path.
    if (typeof Error.stackTraceLimit === 'number' && Error.stackTraceLimit < 64) Error.stackTraceLimit = 64;
    if (!ENVIRONMENT_IS_PTHREAD || typeof self === 'undefined') return;
    self.addEventListener('error', (event) => {
      // A throw here would raise another error event in the same Worker.
      try {
        const error = event.error;
        const trap = error instanceof WebAssembly.RuntimeError;
        const stack = error && error.stack ? String(error.stack) : '';
        err('UE_CRASH_STACK ' + JSON.stringify({ message: String(event.message || error || ''), stack, trap }));
      } catch {
        // The report goes without this stack.
      }
    });
  },
});
