// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { layoutDependencyGraph } from "./GraphComponentLayout";
import type { GraphLayoutRequest, GraphLayoutResponse } from "./useGraphLayout";

// Worker entry point for useGraphLayout. Layout is pure data in and out, so it runs entirely off the main thread.
const workerScope = globalThis as unknown as {
   onmessage: ((event: MessageEvent<GraphLayoutRequest>) => void) | null;
   postMessage(message: GraphLayoutResponse): void;
};

workerScope.onmessage = event => {
   const { id, graph } = event.data;
   try {
      workerScope.postMessage({ id, layout: layoutDependencyGraph(graph) });
   } catch (error) {
      workerScope.postMessage({ id, error: error instanceof Error ? error.message : String(error) });
   }
};
