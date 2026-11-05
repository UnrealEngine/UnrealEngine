// Copyright Epic Games, Inc. All Rights Reserved.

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
