// Copyright Epic Games, Inc. All Rights Reserved.
// @ts-check
// The pthread pool size the page picked before it ran the glue (globalThis.ueProfile.poolSize, page/threads.ts).
// The link's PTHREAD_POOL_SIZE calls this; 1 (the engine's own pthread) when the page gave no size.

addToLibrary({
  $uePthreadPoolSize: () => {
    const size = /** @type {{ ueProfile?: { poolSize?: unknown } }} */ (globalThis).ueProfile?.poolSize;
    return typeof size === 'number' && Number.isInteger(size) && size >= 1 ? size : 1;
  },
});
