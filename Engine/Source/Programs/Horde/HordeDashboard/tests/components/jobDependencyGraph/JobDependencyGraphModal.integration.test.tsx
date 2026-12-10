// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @vitest-environment jsdom
import React, { act } from "react";
import { createRoot, Root } from "react-dom/client";
import { MemoryRouter } from "react-router-dom";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { JobDependencyGraphModal } from "../../../src/components/jobDependencyGraph/JobDependencyGraphModal";
import type { JobDependencyGraphData } from "../../../src/components/jobDependencyGraph/JobDependencyGraphTypes";
import { graphData, installGraphEnvironment, keyDown, nodeElement, settle, step, typeInto } from "./graphTestHarness";

vi.mock("../../../src/styles/theme", async () => {
   const { lightTheme } = await vi.importActual<typeof import("../../../src/styles/lightTheme")>("../../../src/styles/lightTheme");
   return { getHordeTheme: () => lightTheme };
});

const steps = () => [step("root", "Root"), step("leaf", "Leaf", { inputDependencies: ["root"] })];

let root: Root;
let restore: () => void;
let onDismiss: ReturnType<typeof vi.fn>;

function render(data: JobDependencyGraphData = graphData(steps())) {
   act(() => root.render(<MemoryRouter>
      <JobDependencyGraphModal title="Nightly Build" data={data} selection={{}} onSelectionChange={() => undefined} onDismiss={onDismiss} />
   </MemoryRouter>));
}

beforeEach(() => {
   restore = installGraphEnvironment();
   onDismiss = vi.fn();
   const host = document.createElement("div");
   document.body.appendChild(host);
   root = createRoot(host);
});
afterEach(() => {
   act(() => root.unmount());
   restore();
});

describe("JobDependencyGraphModal", () => {
   it("is a labeled blocking dialog with the job title", async () => {
      render();
      await settle();
      const dialog = document.querySelector("[role='dialog']")!;
      expect(dialog.getAttribute("aria-modal")).toBe("true");
      expect(document.getElementById(dialog.getAttribute("aria-labelledby")!)!.textContent).toBe("Dependency Graph");
      expect(dialog.textContent).toContain("Nightly Build");
      act(() => document.querySelector<HTMLElement>(".ms-Overlay")!.click());
      expect(onDismiss).not.toHaveBeenCalled();
   });

   it.each([
      ["the graph", () => document.querySelector("[role='region'][aria-label^='Dependency graph']")!],
      ["a node", () => nodeElement("root")!],
      ["the close button", () => document.querySelector("[aria-label='Close dependency graph']")!],
      ["the closed node search", () => document.querySelector("input[aria-label='Find node']")!],
      ["the closed label picker", () => document.querySelector("input[aria-label='Label']")!],
   ])("closes exactly once on Escape from %s", async (_, target) => {
      render();
      await settle();
      const element = target() as HTMLElement;
      act(() => element.focus());
      keyDown(element, "Escape");
      expect(onDismiss).toHaveBeenCalledTimes(1);
   });

   it("closes an open dropdown on the first Escape and the dialog on the second", async () => {
      render();
      await settle();
      const search = document.querySelector<HTMLInputElement>("input[aria-label='Find node']")!;
      typeInto(search, "lea");
      expect(document.querySelectorAll("button[role='option']")).toHaveLength(1);
      keyDown(search, "Escape");
      expect(onDismiss).not.toHaveBeenCalled();
      expect(document.querySelectorAll("button[role='option']")).toHaveLength(0);
      keyDown(search, "Escape");
      expect(onDismiss).toHaveBeenCalledTimes(1);
   });

   it("closes from the close button", async () => {
      render();
      await settle();
      act(() => document.querySelector<HTMLElement>("[aria-label='Close dependency graph']")!.click());
      expect(onDismiss).toHaveBeenCalledTimes(1);
   });

   it("keeps the dialog usable when the graph fails, and retries it", async () => {
      vi.spyOn(console, "error").mockImplementation(() => undefined);
      let fail = true;
      const data = graphData(steps());
      Object.defineProperty(data, "batches", { get: () => {
         if (fail) {
            throw new Error("boom");
         }
         return graphData(steps()).batches;
      } });
      render(data);
      await settle();
      expect(document.body.textContent).toContain("The dependency graph couldn't be displayed.");
      expect(nodeElement("root")).toBeNull();

      fail = false;
      act(() => [...document.querySelectorAll<HTMLElement>("button")].find(button => button.textContent === "Retry")!.click());
      expect(nodeElement("root")).not.toBeNull();
      keyDown(document.querySelector("[role='region'][aria-label^='Dependency graph']")!, "Escape");
      expect(onDismiss).toHaveBeenCalledTimes(1);
   });
});
