// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { MutableRefObject, useEffect, useRef, useState } from "react";
import { layoutDependencyGraph } from "./GraphComponentLayout";
import type { DependencyGraphLayout, LayoutGraph } from "./GraphLayoutTypes";

export type GraphLayoutRequest = { id: number; graph: LayoutGraph };
export type GraphLayoutResponse = { id: number; layout?: DependencyGraphLayout; error?: string };

export type GraphLayoutState = {
   /** The most recent finished layout. While `pending`, it belongs to the previous graph. */
   layout?: DependencyGraphLayout;
   pending: boolean;
   failed: boolean;
};

type LayoutResult = { graph: LayoutGraph; layout?: DependencyGraphLayout; failed: boolean };

/**
 * Lays out a graph in a Web Worker: large jobs take hundreds of milliseconds, which would otherwise freeze the page.
 * A new layout is computed whenever `graph` changes identity, so memoize it. Without worker support (or if the
 * worker fails to load) the layout runs synchronously instead.
 */
export function useGraphLayout(graph: LayoutGraph, retry = 0): GraphLayoutState {
   const [result, setResult] = useState<LayoutResult>();
   const workerRef = useRef<Worker | null>();
   const latestRequestRef = useRef(0);

   useEffect(() => () => {
      workerRef.current?.terminate();
      workerRef.current = undefined;
   }, []);

   useEffect(() => {
      const id = ++latestRequestRef.current;
      const finish = (layout: DependencyGraphLayout | undefined, error?: unknown) => {
         if (error !== undefined) {
            console.error("Dependency graph layout failed", error);
         }
         if (latestRequestRef.current === id) {
            setResult({ graph, layout, failed: !layout });
         }
      };
      const layoutHere = () => {
         try {
            finish(layoutDependencyGraph(graph));
         } catch (error) {
            finish(undefined, error);
         }
      };

      const worker = getWorker(workerRef);
      if (!worker) {
         layoutHere();
         return;
      }

      const onMessage = (event: MessageEvent<GraphLayoutResponse>) => {
         if (event.data.id === id) {
            finish(event.data.layout, event.data.layout ? undefined : event.data.error);
         }
      };
      const onError = (event: ErrorEvent) => {
         console.warn("Dependency graph layout worker failed; laying out on the main thread", event.message);
         event.preventDefault();
         workerRef.current?.terminate();
         workerRef.current = null;
         layoutHere();
      };
      worker.addEventListener("message", onMessage);
      worker.addEventListener("error", onError);
      worker.postMessage({ id, graph } satisfies GraphLayoutRequest);
      return () => {
         worker.removeEventListener("message", onMessage);
         worker.removeEventListener("error", onError);
      };
   }, [graph, retry]);

   return {
      layout: result?.layout,
      pending: result?.graph !== graph,
      failed: result?.graph === graph && result.failed,
   };
}

/** `undefined`: not created yet. `null`: unavailable, so lay out on the main thread. */
function getWorker(workerRef: MutableRefObject<Worker | null | undefined>): Worker | null {
   if (workerRef.current === undefined) {
      try {
         workerRef.current = typeof Worker === "undefined"
            ? null
            : new Worker(new URL("./graphLayout.worker.ts", import.meta.url), { type: "module" });
      } catch (error) {
         console.warn("Dependency graph layout worker unavailable", error);
         workerRef.current = null;
      }
   }
   return workerRef.current;
}
