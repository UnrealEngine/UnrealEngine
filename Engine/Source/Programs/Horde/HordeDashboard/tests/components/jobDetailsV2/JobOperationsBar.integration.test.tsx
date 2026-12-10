// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @vitest-environment jsdom
import React, { act } from "react";
import { createRoot, Root } from "react-dom/client";
import { MemoryRouter, useLocation, useNavigationType } from "react-router-dom";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import backend from "../../../src/backend";
import { JobOperations } from "../../../src/components/jobDetailsV2/JobOperationsBar";
import { installGraphEnvironment, keyDown, nodeElement, settle, waitFor } from "../jobDependencyGraph/graphTestHarness";

vi.mock("../../../src/styles/Styles", () => ({
   getHordeStyling: () => ({ hordeClasses: { commandBarSmall: "" }, modeColors: { text: "black", background: "white", content: "white" } }),
}));
vi.mock("../../../src/styles/theme", async () => {
   const { lightTheme } = await vi.importActual<typeof import("../../../src/styles/lightTheme")>("../../../src/styles/lightTheme");
   return { getHordeTheme: () => lightTheme };
});
vi.mock("../../../src/components/NotificationDropdown", () => ({ NotificationDropdown: () => <span /> }));

const step = (id: string, extra: Record<string, unknown> = {}) => ({
   id, nodeIdx: 0, name: id.toUpperCase(), state: "Completed", outcome: "Success", error: "None", inputDependencies: [], ...extra,
});

function jobDetails(overrides: Record<string, unknown> = {}) {
   const steps = [step("a"), step("b", { inputDependencies: ["a"] })];
   return {
      jobId: "job-1",
      jobData: { id: "job-1", name: "Nightly", state: "Running", canUpdate: true, streamId: "stream", arguments: [], graphHash: "hash-1" },
      stream: {
         id: "stream", name: "Main", fullname: "Project/Main", project: { id: "project", name: "Project" }, tabs: [], agentTypes: {},
      },
      template: { canRun: true },
      batches: [{ id: "batch-1", groupIdx: 0, state: "Complete", error: "None", steps }],
      labels: [],
      stepArtifacts: new Map(),
      updated: 0,
      getSteps: () => steps,
      stepById: (id: string) => steps.find(item => item.id === id),
      subscribe: () => undefined,
      subscribeToRoot: () => undefined,
      ...overrides,
   } as any;
}

type Observed = { path: string; navigation: string };
let observed: Observed;
function Probe() {
   const location = useLocation();
   observed = { path: `${location.pathname}${location.search}`, navigation: useNavigationType() };
   return null;
}

let root: Root;
let restore: () => void;
let getJobGraph: ReturnType<typeof vi.spyOn>;

function render(details: any, entries = ["/job/job-1?filter=page"]) {
   act(() => root.render(<MemoryRouter initialEntries={entries} initialIndex={entries.length - 1}>
      <Probe />
      <JobOperations jobDetails={details} />
   </MemoryRouter>));
}

const jobButton = () => [...document.querySelectorAll<HTMLButtonElement>("button")].find(button => button.textContent === "Job")!;
const dialog = () => document.querySelector("[role='dialog']");
const inspectorText = () => document.querySelector("section")?.textContent ?? "";
const graphRegion = () => document.querySelector<HTMLElement>("[role='region'][aria-label^='Dependency graph']")!;

async function openFromMenu() {
   act(() => jobButton().click());
   const item = [...document.querySelectorAll<HTMLElement>("[role='menuitem']")]
      .find(menuItem => menuItem.textContent === "Dependency Graph");
   expect(item).toBeDefined();
   act(() => item!.click());
   await waitFor(graphRegion);
}

beforeEach(() => {
   restore = installGraphEnvironment();
   getJobGraph = vi.spyOn(backend, "getJobGraph").mockResolvedValue({ hash: "hash-1", aggregates: [{ name: "Full Build", nodes: ["B"] }] });
   const host = document.createElement("div");
   document.body.appendChild(host);
   root = createRoot(host);
});
afterEach(() => {
   act(() => root.unmount());
   vi.restoreAllMocks();
   restore();
});

describe("JobOperations dependency graph", () => {
   it("opens by pushing a history entry and closes by going back to the page", async () => {
      render(jobDetails());
      await openFromMenu();
      expect(observed).toEqual({ path: "/job/job-1?filter=page&graph=dependencies", navigation: "PUSH" });
      expect(dialog()).not.toBeNull();

      act(() => document.querySelector<HTMLElement>("[aria-label='Close dependency graph']")!.click());
      await settle();
      expect(observed).toEqual({ path: "/job/job-1?filter=page", navigation: "POP" });
      expect(dialog()).toBeNull();
      expect(document.activeElement).toBe(jobButton());
   });

   it("goes back only once when Escape is pressed again before the URL updates", async () => {
      render(jobDetails(), ["/job/job-1?first", "/job/job-1?filter=page"]);
      await openFromMenu();
      act(() => {
         for (let index = 0; index < 2; index++) {
            const event = new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true });
            Object.defineProperty(event, "which", { value: 27 });
            Object.defineProperty(event, "keyCode", { value: 27 });
            graphRegion().dispatchEvent(event);
         }
      });
      await settle();
      expect(observed.path).toBe("/job/job-1?filter=page");
   });

   it("opens a deep link with its node selected and closes it by replacing the URL", async () => {
      render(jobDetails(), ["/job/job-1?filter=page&graph=dependencies&graphNode=b"]);
      await waitFor(graphRegion);
      expect(dialog()).not.toBeNull();
      expect(nodeElement("b")!.getAttribute("aria-pressed")).toBe("true");
      keyDown(graphRegion(), "Escape");
      await settle();
      expect(observed).toEqual({ path: "/job/job-1?filter=page", navigation: "REPLACE" });
   });

   it("mirrors the selection into the address bar without navigating", async () => {
      window.history.replaceState(null, "", "/job/job-1?filter=page&graph=dependencies");
      render(jobDetails(), ["/job/job-1?filter=page&graph=dependencies"]);
      await waitFor(graphRegion);
      act(() => { nodeElement("a")!.dispatchEvent(new MouseEvent("click", { bubbles: true })); });
      expect(window.location.search).toBe("?filter=page&graph=dependencies&graphNode=a");
      expect(observed).toEqual({ path: "/job/job-1?filter=page&graph=dependencies", navigation: "POP" });
      window.history.replaceState(null, "", "/");
   });

   it("closes the graph when an inspector link navigates to the step", async () => {
      render(jobDetails(), ["/job/job-1?filter=page&graph=dependencies&graphNode=b"]);
      await waitFor(graphRegion);
      const stepLink = [...document.querySelectorAll<HTMLAnchorElement>("section a")].find(link => link.textContent === "b")!;
      expect(stepLink.getAttribute("href")).toBe("/job/job-1?filter=page&step=b");
      act(() => stepLink.click());
      await settle();
      expect(observed).toEqual({ path: "/job/job-1?filter=page&step=b", navigation: "PUSH" });
      expect(dialog()).toBeNull();
   });

   it("loads aggregates for the current graph hash and reloads them when the graph changes", async () => {
      const details = jobDetails();
      render(details, ["/job/job-1?graph=dependencies&graphNode=b"]);
      await waitFor(() => inspectorText().includes("Full Build"));
      expect(getJobGraph).toHaveBeenCalledWith("job-1", "hash,aggregates");

      getJobGraph.mockResolvedValue({ hash: "hash-2", aggregates: [{ name: "Expanded Build", nodes: ["B"] }] });
      render({ ...details, jobData: { ...details.jobData, graphHash: "hash-2" } }, ["/job/job-1?graph=dependencies&graphNode=b"]);
      await waitFor(() => inspectorText().includes("Expanded Build"));
      expect(getJobGraph).toHaveBeenCalledTimes(2);
   });

   it("says when aggregates couldn't be loaded instead of showing none", async () => {
      vi.spyOn(console, "error").mockImplementation(() => undefined);
      getJobGraph.mockRejectedValue(new Error("offline"));
      render(jobDetails(), ["/job/job-1?graph=dependencies&graphNode=b"]);
      await waitFor(() => inspectorText().includes("Couldn't load aggregates for this job."));
   });
});
