// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { act } from "react";
import { JobStepOutcome, JobStepState } from "../../../src/backend/Api";
import type { JobDependencyGraphData } from "../../../src/components/jobDependencyGraph/JobDependencyGraphTypes";
import { installGraphTextMock } from "./graphEdgeTestUtils";

// Shared JSDOM setup and fixtures for graph integration tests. Each test file still declares its own vi.mock calls.

export const step = (id: string, name = id.toUpperCase(), extra: Record<string, unknown> = {}) => ({
   id, nodeIdx: 0, name, state: JobStepState.Completed, outcome: JobStepOutcome.Success, error: "None", inputDependencies: [], ...extra,
}) as any;

export const label = (dashboardName: string, steps: string[], dashboardCategory?: string) =>
   ({ dashboardName, dashboardCategory, steps }) as any;

export function graphData(steps: any[], labels: any[] = [], overrides: Partial<JobDependencyGraphData> = {}): JobDependencyGraphData {
   return {
      batches: [{ id: "batch-1", groupIdx: 0, state: "Complete", error: "None", agentId: "agent-1", steps }] as any,
      labels,
      aggregates: { status: "loaded", aggregates: [] },
      ...overrides,
   };
}

class TestResizeObserver {
   constructor(private readonly callback: () => void) { }
   observe() { this.callback(); }
   disconnect() { }
}

/** Installs a 900×600 layout box, a canvas text-metrics mock and frame/observer shims. Returns a cleanup function. */
export function installGraphEnvironment(): () => void {
   (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
   const restoreText = installGraphTextMock();
   const originalObserver = globalThis.ResizeObserver;
   (globalThis as any).ResizeObserver = TestResizeObserver;
   const sizes = [
      Object.getOwnPropertyDescriptor(HTMLElement.prototype, "clientWidth"),
      Object.getOwnPropertyDescriptor(HTMLElement.prototype, "clientHeight"),
   ];
   Object.defineProperty(HTMLElement.prototype, "clientWidth", { configurable: true, get: () => 900 });
   Object.defineProperty(HTMLElement.prototype, "clientHeight", { configurable: true, get: () => 600 });
   const originalCapture = Element.prototype.setPointerCapture;
   Element.prototype.setPointerCapture = () => undefined;
   return () => {
      restoreText();
      (globalThis as any).ResizeObserver = originalObserver;
      if (sizes[0]) {
         Object.defineProperty(HTMLElement.prototype, "clientWidth", sizes[0]);
      } else {
         delete (HTMLElement.prototype as any).clientWidth;
      }
      if (sizes[1]) {
         Object.defineProperty(HTMLElement.prototype, "clientHeight", sizes[1]);
      } else {
         delete (HTMLElement.prototype as any).clientHeight;
      }
      Element.prototype.setPointerCapture = originalCapture;
      document.body.innerHTML = "";
   };
}

/** Lets timers, animation frames and promises run inside act. */
export async function settle(times = 2): Promise<void> {
   for (let index = 0; index < times; index++) {
      await act(async () => { await new Promise(resolve => setTimeout(resolve, 20)); });
   }
}

/** Polls, letting React work in between, until `condition` returns a truthy value. */
export async function waitFor<T>(condition: () => T | null | undefined | false, timeoutMs = 5000): Promise<T> {
   const started = Date.now();
   for (;;) {
      const value = condition();
      if (value) {
         return value;
      }
      if (Date.now() - started > timeoutMs) {
         throw new Error("waitFor timed out");
      }
      await act(async () => { await new Promise(resolve => setTimeout(resolve, 10)); });
   }
}

export function keyDown(target: Element, key: string, init: KeyboardEventInit = {}): KeyboardEvent {
   const keyCodes: Record<string, number> = { Escape: 27, Enter: 13, ArrowDown: 40, ArrowUp: 38, ArrowLeft: 37, ArrowRight: 39 };
   const event = new KeyboardEvent("keydown", { key, bubbles: true, cancelable: true, ...init });
   // Fluent still reads the deprecated keyCode/which.
   Object.defineProperty(event, "keyCode", { value: keyCodes[key] ?? 0 });
   Object.defineProperty(event, "which", { value: keyCodes[key] ?? 0 });
   act(() => { target.dispatchEvent(event); });
   return event;
}

type PointerEventType = "pointerdown" | "pointermove" | "pointerup" | "pointerover" | "pointerout";

export function pointer(target: Element, type: PointerEventType, init: { x?: number; y?: number; relatedTarget?: Element | null } = {}) {
   const event = new MouseEvent(type, {
      bubbles: true,
      cancelable: true,
      clientX: init.x ?? 0,
      clientY: init.y ?? 0,
      button: 0,
      relatedTarget: init.relatedTarget ?? null,
   });
   Object.defineProperty(event, "pointerId", { value: 1 });
   act(() => { target.dispatchEvent(event); });
}

/** Types into an input the way React sees it: through the native value setter, then an input event. */
export function typeInto(input: HTMLInputElement, value: string): void {
   act(() => {
      input.focus();
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, value);
      input.dispatchEvent(new Event("input", { bubbles: true }));
   });
}

export function nodeElement(id: string): SVGGElement | null {
   return document.querySelector<SVGGElement>(`[data-dependency-node='${id}']`);
}

export function renderedNodeIds(): string[] {
   return [...document.querySelectorAll<SVGGElement>("[data-dependency-node]")].map(node => node.dataset.dependencyNode!).sort();
}
