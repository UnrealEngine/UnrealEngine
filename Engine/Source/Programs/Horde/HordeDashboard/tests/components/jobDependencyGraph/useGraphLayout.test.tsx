// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @vitest-environment jsdom
import React, { act } from "react";
import { createRoot, Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { LayoutGraph } from "../../../src/components/jobDependencyGraph/layout/GraphLayoutTypes";
import { GraphLayoutState, useGraphLayout } from "../../../src/components/jobDependencyGraph/layout/useGraphLayout";

const graph = (ids: string[]): LayoutGraph => ({ nodes: new Map(ids.map(id => [id, { name: id }])), edges: [] });

/** Captures posted requests; tests answer them explicitly. */
class FakeWorker extends EventTarget {
   static instances: FakeWorker[] = [];
   requests: any[] = [];
   terminated = false;
   constructor() { super(); FakeWorker.instances.push(this); }
   postMessage(request: any) { this.requests.push(request); }
   terminate() { this.terminated = true; }
   reply(data: unknown) { act(() => { this.dispatchEvent(new MessageEvent("message", { data })); }); }
}

let root: Root;
let state: GraphLayoutState;
const Probe: React.FC<{ graph: LayoutGraph; retry?: number }> = props => {
   state = useGraphLayout(props.graph, props.retry);
   return null;
};
const render = (current: LayoutGraph, retry = 0) => act(() => root.render(<Probe graph={current} retry={retry} />));

beforeEach(() => {
   (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
   root = createRoot(document.createElement("div"));
   FakeWorker.instances = [];
});
afterEach(() => {
   act(() => root.unmount());
   vi.unstubAllGlobals();
   vi.restoreAllMocks();
});

describe("useGraphLayout", () => {
   it("lays out synchronously when workers are unavailable", () => {
      vi.stubGlobal("Worker", undefined);
      render(graph(["a", "b"]));
      expect(state.pending).toBe(false);
      expect([...state.layout!.nodes.keys()].sort()).toEqual(["a", "b"]);
   });

   it("keeps the previous layout while the worker computes, and ignores superseded responses", () => {
      vi.stubGlobal("Worker", FakeWorker);
      const first = graph(["a"]);
      render(first);
      const worker = FakeWorker.instances[0];
      expect(state).toEqual({ layout: undefined, pending: true, failed: false });
      worker.reply({ id: worker.requests[0].id, layout: { nodes: new Map([["a", {}]]) } });
      expect(state.pending).toBe(false);
      const firstLayout = state.layout;

      render(graph(["a", "b"]));
      expect(state.layout).toBe(firstLayout);
      expect(state.pending).toBe(true);
      render(graph(["c"]));
      worker.reply({ id: worker.requests[1].id, layout: { nodes: new Map([["stale", {}]]) } });
      expect(state.layout).toBe(firstLayout);
      worker.reply({ id: worker.requests[2].id, layout: { nodes: new Map([["c", {}]]) } });
      expect([...state.layout!.nodes.keys()]).toEqual(["c"]);
      expect(FakeWorker.instances).toHaveLength(1);
   });

   it("does not lay out again for the same graph object", () => {
      vi.stubGlobal("Worker", FakeWorker);
      const current = graph(["a"]);
      render(current);
      render(current);
      expect(FakeWorker.instances[0].requests).toHaveLength(1);
   });

   it("reports a failed layout and retries on request", () => {
      vi.stubGlobal("Worker", FakeWorker);
      vi.spyOn(console, "error").mockImplementation(() => undefined);
      const current = graph(["a"]);
      render(current);
      const worker = FakeWorker.instances[0];
      worker.reply({ id: worker.requests[0].id, error: "boom" });
      expect(state).toMatchObject({ failed: true, pending: false });
      render(current, 1);
      expect(worker.requests).toHaveLength(2);
      worker.reply({ id: worker.requests[1].id, layout: { nodes: new Map() } });
      expect(state.failed).toBe(false);
   });

   it("falls back to the main thread when the worker fails to load", () => {
      vi.stubGlobal("Worker", FakeWorker);
      vi.spyOn(console, "warn").mockImplementation(() => undefined);
      render(graph(["a"]));
      const worker = FakeWorker.instances[0];
      act(() => { worker.dispatchEvent(new ErrorEvent("error", { message: "failed to load" })); });
      expect(worker.terminated).toBe(true);
      expect([...state.layout!.nodes.keys()]).toEqual(["a"]);
      render(graph(["b"]));
      expect(FakeWorker.instances).toHaveLength(1);
      expect([...state.layout!.nodes.keys()]).toEqual(["b"]);
   });

   it("terminates the worker on unmount", () => {
      vi.stubGlobal("Worker", FakeWorker);
      render(graph(["a"]));
      act(() => root.unmount());
      expect(FakeWorker.instances[0].terminated).toBe(true);
      root = createRoot(document.createElement("div"));
   });
});
