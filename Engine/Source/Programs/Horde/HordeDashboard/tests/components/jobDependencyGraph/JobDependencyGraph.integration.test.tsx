// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @vitest-environment jsdom
import React, { act, useState } from "react";
import { createRoot, Root } from "react-dom/client";
import { MemoryRouter } from "react-router-dom";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { JobStepState } from "../../../src/backend/Api";
import { layoutDependencyGraph } from "../../../src/components/jobDependencyGraph/layout/GraphComponentLayout";
import { JobDependencyGraphWorkspace } from "../../../src/components/jobDependencyGraph/JobDependencyGraphWorkspace";
import type {
   JobDependencyGraphData,
   JobDependencyGraphSelection,
} from "../../../src/components/jobDependencyGraph/JobDependencyGraphTypes";
import { activeEdges, baseEdges } from "./graphEdgeTestUtils";
import {
   graphData,
   installGraphEnvironment,
   keyDown,
   label,
   nodeElement,
   pointer,
   renderedNodeIds,
   settle,
   step,
   typeInto,
} from "./graphTestHarness";

vi.mock("../../../src/styles/theme", async () => {
   const { lightTheme } = await vi.importActual<typeof import("../../../src/styles/lightTheme")>("../../../src/styles/lightTheme");
   return { getHordeTheme: () => lightTheme };
});
vi.mock("../../../src/components/jobDependencyGraph/layout/GraphComponentLayout", async () => {
   type LayoutModule = typeof import("../../../src/components/jobDependencyGraph/layout/GraphComponentLayout");
   const actual = await vi.importActual<LayoutModule>("../../../src/components/jobDependencyGraph/layout/GraphComponentLayout");
   return { ...actual, layoutDependencyGraph: vi.fn(actual.layoutDependencyGraph) };
});

// root -> lib -> app, plus a separate test target that only depends on root.
const steps = () => [
   step("root", "Update Files"),
   step("lib", "Compile Lib", { inputDependencies: ["root"] }),
   step("app", "Compile App", { inputDependencies: ["lib"], orderDependencies: ["root"] }),
   step("test", "Run Tests", { inputDependencies: ["root"], state: JobStepState.Running }),
];
const labels = () => [label("Build", ["app"], "Editor"), label("Tests", ["test"])];

let root: Root;
let restore: () => void;
let selections: JobDependencyGraphSelection[];

function Host(props: { data: JobDependencyGraphData; initial?: JobDependencyGraphSelection }) {
   const [selection, setSelection] = useState<JobDependencyGraphSelection>(props.initial ?? {});
   return <MemoryRouter>
      <JobDependencyGraphWorkspace
         data={props.data}
         selection={selection}
         onSelectionChange={next => { selections.push(next); setSelection(next); }}
         navigation={{ stepLink: id => ({ pathname: "/job/j", search: `?step=${id}` }) }}
      />
   </MemoryRouter>;
}

/** Re-rendering with the same key keeps the host's selection, like a poll; a new key remounts it. */
function render(data: JobDependencyGraphData, initial?: JobDependencyGraphSelection, key = "host") {
   act(() => root.render(<Host key={key} data={data} initial={initial} />));
}

function chooseLabel(text: string) {
   const caret = document.querySelector("input[aria-label='Label']")!.closest(".ms-ComboBox")!.querySelector<HTMLElement>("button")!;
   act(() => caret.click());
   act(() => [...document.querySelectorAll<HTMLElement>("button[role='option']")].find(option => option.textContent === text)!.click());
}

const lastSelection = () => selections[selections.length - 1];
const inspectorHeading = () => document.querySelector<HTMLHeadingElement>("section h3");
const region = () => document.querySelector<HTMLElement>("[role='region'][aria-label^='Dependency graph']")!;
/** The interactive SVG; the edge layers before it are visual only. */
const surface = () => region().querySelector<SVGSVGElement>("svg:not([data-dependency-edge-layer])")!;
const nodesTransform = () => surface().querySelector("g")!.getAttribute("transform");
const click = (element: Element | null) => act(() => { (element as HTMLElement).click(); });
const nodeClick = (id: string) => act(() => { nodeElement(id)!.dispatchEvent(new MouseEvent("click", { bubbles: true })); });

beforeEach(() => {
   restore = installGraphEnvironment();
   selections = [];
   const host = document.createElement("div");
   document.body.appendChild(host);
   root = createRoot(host);
   vi.mocked(layoutDependencyGraph).mockClear();
});
afterEach(() => {
   act(() => root.unmount());
   restore();
});

describe("JobDependencyGraphWorkspace", () => {
   it("renders every step and dependency, and selects a node when it is clicked", () => {
      render(graphData(steps(), labels()));
      expect(renderedNodeIds()).toEqual(["app", "lib", "root", "test"]);
      expect(baseEdges(document)).toHaveLength(4);
      expect(document.body.textContent).toContain("All job labels · 4 nodes · 4 links");

      nodeClick("lib");
      expect(lastSelection()).toEqual({ selectedNodeId: "lib" });
      expect(nodeElement("lib")!.getAttribute("aria-pressed")).toBe("true");
      expect(inspectorHeading()!.textContent).toBe("Compile Lib");
      expect(activeEdges(document).map(edge => edge.getAttribute("data-dependency-edge")).sort()).toEqual([
         "lib\u0000app\u0000required-input",
         "root\u0000lib\u0000required-input",
      ]);
   });

   it("clears the selection when the background is clicked but not after a drag", () => {
      render(graphData(steps()), { selectedNodeId: "lib" });
      pointer(surface(), "pointerdown", { x: 10, y: 10 });
      pointer(surface(), "pointermove", { x: 60, y: 10 });
      pointer(surface(), "pointerup", { x: 60, y: 10 });
      expect(selections).toHaveLength(0);
      pointer(surface(), "pointerdown", { x: 10, y: 10 });
      pointer(surface(), "pointerup", { x: 10, y: 10 });
      expect(lastSelection()).toEqual({ selectedNodeId: undefined });
   });

   it("explains the selected step and moves through its relationships", () => {
      render(graphData(steps()), { selectedNodeId: "app" });
      const inspector = document.querySelector("section")!;
      expect(inspector.textContent).toContain("Completed: Success.");
      expect(inspector.querySelector("a")!.getAttribute("href")).toBe("/job/j?step=app");
      expect(inspector.textContent).toContain("Prerequisites (2)");

      const prerequisite = [...inspector.querySelectorAll("button")].find(button => button.textContent?.includes("Compile Lib"))!;
      act(() => prerequisite.focus());
      click(prerequisite);
      expect(lastSelection()).toEqual({ selectedNodeId: "lib" });
      expect(inspectorHeading()!.textContent).toBe("Compile Lib");
      expect(document.activeElement).toBe(inspectorHeading());
   });

   it("hides and shows node details, moving focus to the remaining control", () => {
      render(graphData(steps()), { selectedNodeId: "app" });
      click(document.querySelector("[aria-label='Hide node details']"));
      expect(inspectorHeading()).toBeNull();
      const show = document.querySelector<HTMLElement>("[aria-label='Show node details']")!;
      expect(document.activeElement).toBe(show);
      click(show);
      expect(document.activeElement).toBe(inspectorHeading());
   });

   it("scopes to a label with its upstream context and keeps only selections inside it", () => {
      render(graphData(steps(), labels()), { labelIndex: 0, selectedNodeId: "root" });
      expect(renderedNodeIds()).toEqual(["app", "lib", "root"]);
      expect(nodeElement("root")!.getAttribute("aria-label")).toContain("upstream context");
      expect(document.body.textContent).toContain("Editor: Build · 3 nodes · 3 links");

      chooseLabel("Tests");
      expect(lastSelection()).toEqual({ labelIndex: 1, selectedNodeId: "root" });
      expect(renderedNodeIds()).toEqual(["root", "test"]);

      render(graphData(steps(), labels()), { labelIndex: 1, selectedNodeId: "test" }, "second");
      chooseLabel("Editor: Build");
      expect(lastSelection()).toEqual({ labelIndex: 0, selectedNodeId: undefined });
   });

   it("widens the scope when a search result outside it is chosen", () => {
      render(graphData(steps(), labels()), { labelIndex: 1 });
      expect(renderedNodeIds()).toEqual(["root", "test"]);
      const search = document.querySelector<HTMLInputElement>("input[aria-label='Find node']")!;
      typeInto(search, "compile a");
      const option = [...document.querySelectorAll("button[role='option']")].find(item => item.textContent?.includes("Compile App"))!;
      expect(option.textContent).toContain("outside the current view");
      click(option);
      expect(lastSelection()).toEqual({ selectedNodeId: "app", labelIndex: undefined });
      expect(renderedNodeIds()).toEqual(["app", "lib", "root", "test"]);
   });

   it("picks the best match when Enter is pressed on typed text", () => {
      render(graphData(steps()));
      const search = document.querySelector<HTMLInputElement>("input[aria-label='Find node']")!;
      typeInto(search, "tests");
      keyDown(search, "Enter");
      expect(lastSelection()).toEqual({ selectedNodeId: "test" });
   });

   it("focuses and resets a node's chain", () => {
      render(graphData(steps()), { selectedNodeId: "lib" });
      click([...document.querySelectorAll("button")].find(button => button.textContent === "Focus selected chain")!);
      expect(renderedNodeIds()).toEqual(["app", "lib", "root"]);
      expect(document.body.textContent).toContain("Chain of Compile Lib · 3 of 4 nodes");
      click([...document.querySelectorAll("button")].find(button => button.textContent === "Reset chain filter")!);
      expect(renderedNodeIds()).toEqual(["app", "lib", "root", "test"]);
   });

   it("reuses the layout for status-only polls and lays out again when the structure changes", () => {
      render(graphData(steps()));
      expect(layoutDependencyGraph).toHaveBeenCalledTimes(1);
      render(graphData(steps().map(item => ({ ...item, state: JobStepState.Running }))));
      expect(layoutDependencyGraph).toHaveBeenCalledTimes(1);
      expect(nodeElement("root")!.getAttribute("aria-label")).toContain("Running");
      render(graphData([...steps(), step("extra")]));
      expect(layoutDependencyGraph).toHaveBeenCalledTimes(2);
   });

   it("reports a selected step that disappears and moves focus off removed nodes", async () => {
      render(graphData(steps()), { selectedNodeId: "test" });
      act(() => nodeElement("test")!.focus());
      render(graphData(steps().filter(item => item.id !== "test")));
      expect(document.activeElement).toBe(region());
      await settle();
      expect(document.body.textContent).toContain("Step test isn't in the latest job data.");
      click(document.querySelector("[aria-label='Clear selection']"));
      expect(lastSelection()).toEqual({ selectedNodeId: undefined });
   });

   it("offers to clear a label the job doesn't have, and explains empty labels", async () => {
      render(graphData(steps(), labels()), { labelIndex: 7 });
      await settle();
      expect(document.body.textContent).toContain("This job doesn't have the requested label.");
      click([...document.querySelectorAll("button")].find(button => button.textContent === "Show all labels")!);
      expect(lastSelection()).toEqual({ labelIndex: undefined, selectedNodeId: undefined });

      render(graphData(steps(), [label("Empty", [])]), { labelIndex: 0 }, "empty-label");
      await settle();
      expect(document.body.textContent).toContain("No steps in this job belong to this label.");
      render(graphData([]), undefined, "no-steps");
      await settle();
      expect(document.body.textContent).toContain("This job has no steps yet.");
   });

   it("summarizes data problems once instead of listing every reference", async () => {
      render(graphData([step("a", "A", { inputDependencies: ["x", "y"] })]));
      await settle();
      expect(document.body.textContent).toContain("2 referenced steps weren't returned by the server; they are shown in grey.");
   });

   it("moves keyboard focus spatially, selects with Enter and zooms with the keyboard", () => {
      render(graphData(steps()));
      act(() => nodeElement("root")!.focus());
      keyDown(nodeElement("root")!, "ArrowRight");
      const focused = (document.activeElement as SVGGElement).dataset.dependencyNode;
      expect(["lib", "test"]).toContain(focused);
      keyDown(document.activeElement!, "Enter");
      expect(lastSelection()).toEqual({ selectedNodeId: focused });

      const before = nodesTransform();
      keyDown(region(), "+");
      expect(nodesTransform()).not.toBe(before);
      keyDown(region(), "0");
      expect(nodesTransform()).toBe(before);
   });

   it("renders only nodes near the viewport for large jobs, keeping the selected node", () => {
      const many = Array.from({ length: 700 }, (_, index) => step(`n${index}`, `Node ${index}`));
      render(graphData(many), { selectedNodeId: "n699" });
      const rendered = renderedNodeIds();
      expect(rendered.length).toBeGreaterThan(0);
      expect(rendered.length).toBeLessThan(700);
      expect(rendered).toContain("n699");
   });

   it("shows aggregate membership, loading and failure states", async () => {
      const aggregates = { status: "loaded" as const, aggregates: [{ name: "Full Build", nodes: ["Compile App"] }] };
      render(graphData(steps(), [], { aggregates }), { selectedNodeId: "app" });
      expect(document.querySelector("section")!.textContent).toContain("Aggregates (1)Full Build");
      render(graphData(steps(), [], { aggregates: { status: "loading" } }), { selectedNodeId: "app" });
      expect(document.querySelector("section")!.textContent).toContain("Loading aggregates…");
      render(graphData(steps(), [], { aggregates: { status: "failed" } }), { selectedNodeId: "app" });
      expect(document.querySelector("section")!.textContent).toContain("Couldn't load aggregates for this job.");
      await settle(1);
   });

   it("shows when live updates have stopped", async () => {
      render(graphData(steps(), [], { error: "Network error" }));
      await settle();
      expect(document.body.textContent).toContain("Live updates stopped: Network error. Showing the last loaded data.");
   });
});
