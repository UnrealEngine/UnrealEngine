// Copyright Epic Games, Inc. All Rights Reserved.
// Test only, never staged with a page: an init script for run_page.py (webrun.py run --init-script fault_createbuffer.js).
// It makes the page's GPUDevice.createBuffer throw for one buffer mapped at creation, as the browser does when it cannot
// allocate the mapping (a RangeError), so the engine's handling of that failure runs through the real WebGPU bindings.
// The page's query picks the create: failCreateBuffer=size:<bytes>,usage:<GPUBufferUsage bits>,nth:<k> (size, usage or
// both), the k-th create mapped at creation that matches (1, the first, by default); a spec with any other key or value
// arms nothing and says so. The injection prints
// "FAULT createBuffer injected size=<n> usage=<u> nth=<k>"; creates that are not mapped at creation are never matched.
(() => {
  const spec = new URLSearchParams(location.search).get('failCreateBuffer');
  if (!spec || typeof GPUDevice === 'undefined') {
    return;
  }
  // strict: only size, usage and nth, each once, as non-negative integers; anything else arms nothing and says so
  const want = {};
  for (const part of spec.split(',')) {
    const match = /^(size|usage|nth):(\d+)$/.exec(part.trim());
    if (!match || match[1] in want) {
      console.log(`FAULT createBuffer bad spec ${spec} (expected size:<n>[,usage:<n>][,nth:<n>])`);
      return;
    }
    want[match[1]] = Number(match[2]);
  }
  if (want.size !== undefined && (want.size === 0 || want.size % 4 !== 0)) {
    console.log(`FAULT createBuffer bad spec ${spec} (a size mapped at creation is a non-zero multiple of 4)`);
    return;
  }
  if (want.size === undefined && want.usage === undefined) {
    console.log(`FAULT createBuffer bad spec ${spec} (give size or usage)`);
    return;
  }
  if (want.nth === 0) {
    console.log(`FAULT createBuffer bad spec ${spec} (nth counts from 1)`);
    return;
  }
  const nth = want.nth || 1;
  let seen = 0;
  const createBuffer = GPUDevice.prototype.createBuffer;
  GPUDevice.prototype.createBuffer = function (desc) {
    if (desc && desc.mappedAtCreation && (want.size === undefined || Number(desc.size) === want.size)
        && (want.usage === undefined || Number(desc.usage) === want.usage) && ++seen === nth) {
      console.log(`FAULT createBuffer injected size=${desc.size} usage=${desc.usage} nth=${nth}`);
      throw new RangeError('injected: the mapping could not be allocated');
    }
    return createBuffer.call(this, desc);
  };
  console.log(`FAULT createBuffer armed size=${want.size} usage=${want.usage} nth=${nth}`);
})();
