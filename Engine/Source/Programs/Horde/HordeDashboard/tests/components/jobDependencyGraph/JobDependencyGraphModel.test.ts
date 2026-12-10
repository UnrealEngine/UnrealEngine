// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from "vitest";
import { JobStepOutcome, JobStepState } from "../../../src/backend/Api";
import { explainStepExecution } from "../../../src/components/jobDependencyGraph/model/GraphExecution";
import { buildGraphScope, restrictScopeToChain, searchDependencyNodes } from "../../../src/components/jobDependencyGraph/model/GraphScope";
import {
   buildDependencyGraph,
   computeDependencyChain,
   sortGraphLabels,
} from "../../../src/components/jobDependencyGraph/model/JobDependencyGraphModel";

const step = (id: string, name: string, extra: Record<string, unknown> = {}) => ({
   id, nodeIdx: Number(id.replace(/\D/g, "")) || 0, name, state: JobStepState.Completed, outcome: JobStepOutcome.Success,
   error: "None", properties: {}, allowRetry: false, runEarly: false, warnings: true, ...extra,
} as any);
const batch = (steps: any[]) => ({
   id: "batch", groupIdx: 0, state: "Complete", error: "None", steps, agentType: "agent", weightedPriority: 0,
} as any);
const label = (dashboardName: string, steps: string[]) => ({ dashboardName, steps }) as any;
const modelOf = (steps: any[], labels?: any[]) => buildDependencyGraph({ batches: [batch(steps)], labels });
/** An edge key, as built by the model. */
const key = (prerequisiteId: string, dependentId: string, kind = "required-input") =>
   `${prerequisiteId}\u0000${dependentId}\u0000${kind}`;

describe("JobDependencyGraphModel", () => {
   it("normalizes typed edges without mutating the response and keeps duplicate names distinct", () => {
      const source = [batch([
         step("a", "Compile"),
         step("b", "Compile", { inputDependencies: ["a"], optionalInputDependencies: ["a"], orderDependencies: ["a", "missing"] }),
      ])];
      const before = JSON.stringify(source);
      const model = buildDependencyGraph({ batches: source });
      expect(JSON.stringify(source)).toBe(before);
      expect(model.edges.map(edge => edge.kind)).toEqual(["required-input", "order"]);
      expect(model.edges.find(edge => edge.kind === "required-input")).toMatchObject({ prerequisiteId: "a", dependentId: "b" });
      expect(model.nodes.get("missing")?.unavailable).toBe(true);
      expect(model.nodes.get("a")?.sameNameCount).toBe(2);
      expect(model.diagnostics.filter(diagnostic => diagnostic.kind === "missing-reference")).toHaveLength(1);
      const optionalOrder = modelOf([step("p", "P"), step("q", "Q", { optionalInputDependencies: ["p"], orderDependencies: ["p"] })]);
      expect(optionalOrder.edges).toHaveLength(1);
      expect(optionalOrder.edges[0].kind).toBe("optional-input");
   });

   it("keeps the topology key stable across status-only changes and changes it for structural ones", () => {
      const steps = [step("a", "A"), step("b", "B", { inputDependencies: ["a"] })];
      const labels = [label("Main", ["b"])];
      const first = modelOf(steps, labels);
      const running = modelOf([steps[0], { ...steps[1], state: JobStepState.Running }], labels);
      const orderOnly = modelOf([steps[0], { ...steps[1], inputDependencies: [], orderDependencies: ["a"] }], labels);
      expect(running.topologyKey).toBe(first.topologyKey);
      expect(modelOf([...steps, step("c", "C")], labels).topologyKey).not.toBe(first.topologyKey);
      expect(orderOnly.topologyKey).not.toBe(first.topologyKey);
      expect(modelOf(steps, [label("Main", ["a", "b"])]).topologyKey).not.toBe(first.topologyKey);
      expect(first.topologyKey.length).toBeLessThan(20);
   });

   it("computes the exact transitive directed chain without weak-component leakage", () => {
      const model = modelOf([
         step("u2", "U2"),
         step("u1", "U1", { inputDependencies: ["u2"], optionalInputDependencies: ["u2"] }),
         step("anchor", "Anchor", { inputDependencies: ["u1"], optionalInputDependencies: ["u1"], orderDependencies: ["u1"] }),
         step("d1", "D1", { optionalInputDependencies: ["anchor"] }),
         step("d2", "D2", { orderDependencies: ["d1"] }),
         step("side", "Side", { inputDependencies: ["u1"] }),
         step("isolate", "Isolate"),
      ]);
      const chain = computeDependencyChain(model, "anchor");
      expect([...chain.nodeIds].sort()).toEqual(["anchor", "d1", "d2", "u1", "u2"]);
      expect([...chain.edgeKeys].sort()).toEqual([
         key("anchor", "d1", "optional-input"), key("d1", "d2", "order"), key("u1", "anchor"), key("u2", "u1"),
      ]);
      expect(chain.edgeDepths).toEqual(new Map([
         [key("u1", "anchor"), { direction: "prerequisite", depth: 1 }],
         [key("u2", "u1"), { direction: "prerequisite", depth: 2 }],
         [key("anchor", "d1", "optional-input"), { direction: "dependent", depth: 1 }],
         [key("d1", "d2", "order"), { direction: "dependent", depth: 2 }],
      ]));
      expect(chain.nodeIds.has("side")).toBe(false);
      expect(computeDependencyChain(model, "isolate"))
         .toMatchObject({ nodeIds: new Set(["isolate"]), edgeKeys: new Set(), edgeDepths: new Map() });
   });

   it("retains mixed upstream context for a label and excludes downstream consumers", () => {
      const model = modelOf([
         step("root", "Root"),
         step("optional", "Optional", { optionalInputDependencies: ["root"] }),
         step("label", "Label", { orderDependencies: ["optional"] }),
         step("downstream", "Downstream", { inputDependencies: ["label"] }),
      ], [label("Smoke", ["label"])]);
      const scope = buildGraphScope(model, 0);
      expect(scope.memberIds).toEqual(["label"]);
      expect([...scope.contextIds].sort()).toEqual(["optional", "root"]);
      expect(scope.nodeIds).not.toContain("downstream");
      expect(scope.edges).toHaveLength(2);
      expect(buildGraphScope(model, 5)).toMatchObject({ invalidLabel: true, nodeIds: [] });
   });

   it("preserves member first occurrence and natural scope ordering with a wide prerequisite queue", () => {
      const model = modelOf([
         step("z", "Build 10", { inputDependencies: ["a", "b"] }),
         step("a", "Build 2", { inputDependencies: ["root"] }),
         step("b", "Build 1", { inputDependencies: ["root"] }),
         step("root", "Root"),
         step("downstream", "Downstream", { inputDependencies: ["z"] }),
      ], [label("Ordered", ["z", "z", "a"])]);
      const scope = buildGraphScope(model, 0);
      expect(scope.memberIds).toEqual(["z", "a"]);
      expect(scope.nodeIds).toEqual(["b", "a", "z", "root"]);
      expect(scope.edges.map(edge => edge.key)).toEqual([key("a", "z"), key("b", "z"), key("root", "a"), key("root", "b")]);
   });

   it("narrows a scope to one node's chain", () => {
      const model = modelOf([
         step("root", "Root"),
         step("left", "Left", { inputDependencies: ["root"] }),
         step("right", "Right", { inputDependencies: ["root"] }),
         step("leaf", "Leaf", { inputDependencies: ["left"] }),
      ]);
      const chain = restrictScopeToChain(buildGraphScope(model), model, "left");
      expect([...chain.nodeIds].sort()).toEqual(["leaf", "left", "root"]);
      expect(chain.edges.map(edge => edge.key).sort()).toEqual([key("left", "leaf"), key("root", "left")]);
   });

   it("searches the whole job with literal ranking and flags results outside the scope", () => {
      const model = modelOf([step("id-special", "A+B"), step("id-other", "A+Build")], [label("One", ["id-special"])]);
      const scopeIds = new Set(buildGraphScope(model, 0).nodeIds);
      expect(searchDependencyNodes(model, "A+", scopeIds).map(result => result.node.id)).toEqual(["id-special", "id-other"]);
      expect(searchDependencyNodes(model, " id-special ", scopeIds)[0]).toMatchObject({ outsideScope: false });
      expect(searchDependencyNodes(model, "id-other", scopeIds)[0]).toMatchObject({ outsideScope: true });
      expect(searchDependencyNodes(model, "", scopeIds)).toHaveLength(2);
      expect(searchDependencyNodes(model, "nothing", scopeIds)).toHaveLength(0);
   });

   it("explains pending prerequisites, tolerated optional failures, missing references, and failed requirements", () => {
      const model = modelOf([
         step("required", "Required", { state: JobStepState.Running }),
         step("optional", "Optional", { outcome: JobStepOutcome.Failure }),
         step("waiting", "Waiting", {
            state: JobStepState.Waiting, inputDependencies: ["required"], optionalInputDependencies: ["optional", "missing"],
         }),
         step("failed", "Failed", { state: JobStepState.Skipped }),
         step("skipped", "Skipped", { state: JobStepState.Skipped, inputDependencies: ["failed"] }),
      ]);
      const waiting = explainStepExecution(model, "waiting");
      expect(waiting.summary).toBe("Waiting for 1 prerequisite to finish.");
      expect(waiting.prerequisites.map(item => item.disposition)).toEqual(expect.arrayContaining(["pending", "tolerated", "unknown"]));
      expect(explainStepExecution(model, "skipped").summary).toBe("Skipped. A required prerequisite didn't succeed.");
      expect(explainStepExecution(model, "missing").summary).toContain("wasn't returned");
   });

   it("says when a waiting step has no running prerequisite", () => {
      const model = modelOf([
         step("unknown", "Unknown", { outcome: JobStepOutcome.Unspecified }),
         step("optional", "Optional", { state: JobStepState.Skipped }),
         step("waiting", "Waiting", {
            state: JobStepState.Waiting, inputDependencies: ["unknown"], optionalInputDependencies: ["optional"],
         }),
      ]);
      const explanation = explainStepExecution(model, "waiting");
      expect(explanation.summary).toBe("Waiting, but no prerequisite is still running. Check the prerequisites below.");
      expect(explanation.prerequisites.map(item => item.disposition).sort()).toEqual(["unknown", "unresolved"]);
      const scheduled = modelOf([step("done", "Done"), step("next", "Next", { state: JobStepState.Waiting, inputDependencies: ["done"] })]);
      expect(explainStepExecution(scheduled, "next").summary).toBe("All prerequisites have finished; waiting to be scheduled.");
   });

   it("describes each prerequisite by kind without repeating its raw state", () => {
      const model = modelOf([
         step("pending-order", "Pending order", { state: JobStepState.Running }),
         step("optional-success", "Optional success"),
         step("optional-failure", "Optional failure", { outcome: JobStepOutcome.Failure }),
         step("failed-order", "Failed order", { outcome: JobStepOutcome.Failure }),
         step("cancelled", "Cancelled", { state: JobStepState.Running, abortRequested: true, cancellationReason: "capacity" }),
         step("input", "Input"),
         step("selected", "Selected", {
            state: JobStepState.Waiting,
            inputDependencies: ["cancelled", "input"],
            optionalInputDependencies: ["optional-success", "optional-failure"],
            orderDependencies: ["pending-order", "failed-order", "missing", "unspecified"],
         }),
         step("unspecified", "Unspecified", { outcome: JobStepOutcome.Unspecified }),
      ]);
      const { prerequisites } = explainStepExecution(model, "selected");
      const text = (id: string) => prerequisites.find(item => item.edgeKey.startsWith(`${id}\u0000`))?.text;
      expect(text("pending-order")).toBe("Not finished yet.");
      expect(text("optional-success")).toBe("Finished.");
      expect(text("optional-failure")).toBe("Failed, but this input is optional.");
      expect(text("failed-order")).toBe("Failed, but this is only an ordering dependency.");
      expect(text("cancelled")).toBe("Cancellation requested.");
      expect(text("input")).toBe("Succeeded.");
      expect(text("missing")).toBe("Not returned by the server.");
      expect(text("unspecified")).toBe("Completed without a reported outcome.");
   });

   it("summarizes completed steps and reports cancellation facts once", () => {
      const model = modelOf([
         step("input", "Input"),
         step("dependent", "Dependent", { abortRequested: true, inputDependencies: ["input"] }),
         step("aborted", "Aborted", { state: JobStepState.Aborted, cancellationReason: "capacity", abortedByUserInfo: { name: "Ada" } }),
         step("metadata", "Metadata", {
            state: JobStepState.Running, cancellationReason: "maintenance", abortedByUserInfo: { name: "Bea" },
         }),
         step("terminal", "Terminal", { state: JobStepState.Aborted }),
      ]);
      const explain = (id: string) => explainStepExecution(model, id);
      expect(explain("input").summary).toBe("Completed: Success.");
      expect(explain("dependent")).toMatchObject({ summary: "Completed: Success.", notes: ["Cancellation was requested."] });
      expect(explain("aborted")).toMatchObject({ summary: "Aborted: capacity by Ada.", notes: [] });
      expect(explain("metadata")).toMatchObject({ summary: "Running.", notes: ["Cancellation reported: maintenance by Bea."] });
      expect(explain("terminal")).toMatchObject({ summary: "Aborted.", notes: [] });
      expect(explainStepExecution(model, "input", { reason: "superseded", by: "Cy" }).notes)
         .toEqual(["The job was cancelled: superseded by Cy."]);
   });

   it("sorts labels naturally by category and name without changing label indexes", () => {
      const model = buildDependencyGraph({ labels: [
         { dashboardCategory: "z", dashboardName: "Build 10", steps: [] },
         { dashboardCategory: "a", dashboardName: "Build 2", steps: [] },
         { dashboardCategory: "a", dashboardName: "Build 2", steps: [] },
         { dashboardCategory: "", dashboardName: "A+B", steps: [] },
      ] as any, defaultLabel: { dashboardName: "Other steps", steps: [] } as any });
      expect(model.labels.map(label => label.index)).toEqual([0, 1, 2, 3, 4]);
      expect(model.labels[4]).toMatchObject({ isDefault: true, name: "Other steps" });
      expect(sortGraphLabels(model.labels).map(label => `${label.category ?? ""}:${label.sortName}`)).toEqual([
         ":A+B", ":Other steps", "a:Build 2", "a:Build 2", "z:Build 10",
      ]);
   });

   it("detects self references and cycles without recursion and resolves direction by shortest depth", () => {
      const model = modelOf([step("a", "A", { inputDependencies: ["a", "b"] }), step("b", "B", { inputDependencies: ["a"] })]);
      expect([...model.diagnostics.find(diagnostic => diagnostic.kind === "cycle")!.ids].sort()).toEqual(["a", "b"]);
      expect(computeDependencyChain(model, "a").edgeDepths).toEqual(new Map([
         [key("a", "a"), { direction: "ambiguous", depth: 1 }],
         [key("b", "a"), { direction: "prerequisite", depth: 1 }],
         [key("a", "b"), { direction: "dependent", depth: 1 }],
      ]));
   });

   it("reports equal-depth directional ambiguity in a longer cycle", () => {
      const model = modelOf([
         step("a", "A", { inputDependencies: ["c"] }),
         step("b", "B", { inputDependencies: ["a"] }),
         step("c", "C", { inputDependencies: ["b"] }),
      ]);
      expect(computeDependencyChain(model, "a").edgeDepths).toEqual(new Map([
         [key("c", "a"), { direction: "prerequisite", depth: 1 }],
         [key("b", "c"), { direction: "ambiguous", depth: 2 }],
         [key("a", "b"), { direction: "dependent", depth: 1 }],
      ]));
   });

   it("chooses one record for a duplicated ID regardless of response order", () => {
      const first = batch([step("dup", "Same", { inputDependencies: ["first"] }), step("first", "First")]);
      first.id = "z-batch";
      const second = batch([step("dup", "Same", { inputDependencies: ["second"] }), step("second", "Second")]);
      second.id = "a-batch";
      const forward = buildDependencyGraph({ batches: [first, second] });
      const reverse = buildDependencyGraph({ batches: [second, first] });
      expect(forward.nodes.get("dup")?.batch?.id).toBe("a-batch");
      expect(forward.edges.map(edge => edge.key)).toEqual(reverse.edges.map(edge => edge.key));
      expect(forward.edges.some(edge => edge.prerequisiteId === "second" && edge.dependentId === "dup")).toBe(true);
      expect(forward.diagnostics.some(diagnostic => diagnostic.kind === "duplicate-step-id")).toBe(true);
   });
});
