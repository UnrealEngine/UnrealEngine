// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from "vitest";
import { JobStepOutcome, JobStepState } from "../../../src/backend/Api";
import { buildDependencyGraph } from "../../../src/components/jobDependencyGraph/model/JobDependencyGraphModel";
import { layoutDependencyGraph } from "../../../src/components/jobDependencyGraph/layout/GraphComponentLayout";
import { GRAPH_WAYPOINT_CAP } from "../../../src/components/jobDependencyGraph/layout/GraphLayoutTypes";
import { fitGraph, visibleGraphNodes } from "../../../src/components/jobDependencyGraph/layout/GraphViewport";
import { flattenCubic as flattenGraphCubic, segmentIntersectsRect as graphSegmentIntersectsRect } from "./graphEdgeTestUtils";

const s = (id: string, deps: string[] = []) => ({
   id, nodeIdx: 0, name: id, state: JobStepState.Completed, outcome: JobStepOutcome.Success, error: "None",
   properties: {}, allowRetry: false, runEarly: false, warnings: true, inputDependencies: deps,
} as any);
const modelFor = (steps: any[]) => buildDependencyGraph({
   batches: [{ id: "b", groupIdx: 0, state: "Complete", error: "None", steps, agentType: "a", weightedPriority: 0 } as any],
});

type Layout = ReturnType<typeof layoutDependencyGraph>;
type Route = Layout["routes"][number];
/** Node positions in layout order, for comparing two layouts. */
const positions = (layout: Layout) => [...layout.nodes.entries()].map(([id, node]) => [id, node.x, node.y]);
const routeBetween = (layout: Layout, prerequisiteId: string, dependentId: string) =>
   layout.routes.find(route => route.edge.prerequisiteId === prerequisiteId && route.edge.dependentId === dependentId);
const lastSegment = (route: Route) => route.segments[route.segments.length - 1];

function sparseLongEdgeSteps(shortcutPlatforms: number[] = []) {
   const editors = ["win-editor", "mac-editor", "win-tools", "mac-tools"].map(id => s(id, ["update-files"]));
   const shortcutSet = new Set(shortcutPlatforms);
   const platforms = Array.from({ length: 8 }, (_, index) => {
      const editor = editors[index % editors.length].id;
      return s(`platform-${index}`, shortcutSet.has(index) ? [editor, "update-files"] : [editor]);
   });
   return [s("update-files"), ...editors, ...platforms];
}

function assertRoutesClear(layout: Layout) {
   const nodes = [...layout.nodes.values()];
   for (const route of layout.routes) {
      for (const [segmentIndex, segment] of route.segments.entries()) {
         const points = flattenGraphCubic(segment);
         for (let index = 0; index + 1 < points.length; index++) {
            for (const node of nodes) {
               const trimStart = segmentIndex === 0 && index === 0 && route.edge.prerequisiteId === node.id;
               const lastPoint = segmentIndex === route.segments.length - 1 && index + 2 === points.length;
               const trimEnd = lastPoint && route.edge.dependentId === node.id;
               const start = { ...points[index] };
               const end = { ...points[index + 1] };
               if (trimStart) {
                  const dx = Math.sign(end.x - start.x);
                  const dy = Math.sign(end.y - start.y);
                  start.x += dx * 3;
                  start.y += dy * 3;
               }
               if (trimEnd) {
                  const dx = Math.sign(end.x - start.x);
                  const dy = Math.sign(end.y - start.y);
                  end.x -= dx * 3;
                  end.y -= dy * 3;
               }
               expect(graphSegmentIntersectsRect(start, end, node, 2), `${route.edge.key} crosses ${node.id}`).toBe(false);
            }
         }
      }
   }
}

describe("JobDependencyGraphLayout", () => {
   it("lays out chains deterministically and routes parallel edge types", () => {
      const model = modelFor([s("a"), s("b", ["a"])]);
      const layout = layoutDependencyGraph(model);
      expect(layout.nodes.get("a")?.x).toBe(0);
      expect(layout.nodes.get("a")).not.toHaveProperty("step");
      expect(layout.nodes.get("a")).not.toHaveProperty("batch");
      expect(layout.nodes.get("b")?.x).toBeGreaterThan(layout.nodes.get("a")!.x);
      expect(layout.routes.every(route => Number.isFinite(route.bounds.x))).toBe(true);
      const mixed = modelFor([s("a"), { ...s("b", ["a"]), optionalInputDependencies: ["a"], orderDependencies: ["a"] }]);
      const routes = layoutDependencyGraph(mixed).routes;
      expect(new Set(routes.map(route => route.path))).toHaveLength(1);
      expect(routes[0].edge.kind).toBe("required-input");
      const transitive = layoutDependencyGraph(modelFor([s("a"), s("b", ["a"]), s("c", ["b", "a"])]));
      const transitiveRoute = routeBetween(transitive, "a", "c")!;
      expect(transitive.waypoints).toHaveLength(1);
      expect(transitiveRoute.bounds.height).toBeGreaterThan(0);
      expect(Number.isFinite(transitiveRoute.bounds.y)).toBe(true);
      assertRoutesClear(transitive);
      const transitiveNode = transitive.nodes.get("b")!;
      const middle = transitiveNode.y + transitiveNode.height / 2;
      const rightEdge = { x: transitiveNode.x + transitiveNode.width, y: middle };
      const leftEdge = { x: transitiveNode.x, y: middle };
      expect(graphSegmentIntersectsRect(rightEdge, leftEdge, transitiveNode)).toBe(true);
   });

   it("uses shared center boundary ports and permits overlapping fan routes", () => {
      const layout = layoutDependencyGraph(modelFor([s("a"), s("b", ["a"]), s("c", ["a"]), s("d", ["b", "c"])]));
      const outgoing = layout.routes.filter(route => route.edge.prerequisiteId === "a");
      const incoming = layout.routes.filter(route => route.edge.dependentId === "d");
      expect(new Set(outgoing.map(route => `${route.segments[0].p0.x},${route.segments[0].p0.y}`)).size).toBe(1);
      expect(new Set(incoming.map(route => `${lastSegment(route).p3.x},${lastSegment(route).p3.y}`)).size).toBe(1);
      expect(new Set(incoming.map(route => `${lastSegment(route).p2.x},${lastSegment(route).p2.y}`)).size).toBe(1);
      expect(new Set(outgoing.map(route => `${route.segments[0].p1.x},${route.segments[0].p1.y}`)).size).toBe(1);
      expect(outgoing.every(route => route.segments.length === 1)).toBe(true);
      expect(incoming.every(route => route.segments.length === 1)).toBe(true);
      const span = (route: Route) => route.segments[0].p3.x - route.segments[0].p0.x;
      outgoing.forEach(route => expect(route.segments[0].p1.x - route.segments[0].p0.x).toBeCloseTo(span(route) * .42));
      incoming.forEach(route => expect(route.segments[0].p3.x - route.segments[0].p2.x).toBeCloseTo(span(route) * .42));
      expect(layout.nodes.get("b")!.x - layout.nodes.get("a")!.x).toBe(208 + 288);
      assertRoutesClear(layout);
   });

   it("keeps skipped-rank routes clear of every side branch in either response order", () => {
      const branches = Array.from({ length: 10 }, (_, index) => s(`b${index}`, ["a"]));
      const steps = [s("a"), ...branches, s("c", ["a", ...branches.map(branch => branch.id)])];
      for (const response of [steps, [...steps].reverse()]) {
         const layout = layoutDependencyGraph(modelFor(response));
         assertRoutesClear(layout);
         const route = routeBetween(layout, "a", "c")!;
         expect(route.segments.length).toBeGreaterThan(4);
      }
   });

   it("keeps sparse real-node ranks compact as skipped-edge count grows", () => {
      const compact = layoutDependencyGraph(modelFor(sparseLongEdgeSteps()));
      const shortcuts = layoutDependencyGraph(modelFor(sparseLongEdgeSteps([0, 1])))
      const rankOne = ["win-editor", "mac-editor", "win-tools", "mac-tools"];
      const compactYs = rankOne.map(id => compact.nodes.get(id)!.y);
      const shortcutYs = rankOne.map(id => shortcuts.nodes.get(id)!.y);
      expect(compactYs.slice(1).map((y, index) => y - compactYs[index])).toEqual([48, 48, 48]);
      expect(shortcutYs.slice(1).map((y, index) => y - shortcutYs[index])).toEqual([48, 48, 48]);
      expect(Math.max(...compactYs) + 32 - Math.min(...compactYs)).toBe(176);
      expect(Math.max(...shortcutYs) + 32 - Math.min(...shortcutYs)).toBe(176);
      expect(rankOne.map(id => shortcuts.nodes.get(id)!.y)).toEqual(compactYs);
   });

   it("shares existing skipped-rank corridors without changing real-node placement", () => {
      const layout = layoutDependencyGraph(modelFor(sparseLongEdgeSteps([0, 1, 2, 3, 4, 5, 6, 7])));
      const rankOne = ["win-editor", "mac-editor", "win-tools", "mac-tools"];
      const ys = rankOne.map(id => layout.nodes.get(id)!.y);
      expect(Math.max(...ys) + 32 - Math.min(...ys)).toBe(176);
      const longRoutes = layout.routes.filter(route =>
         route.edge.prerequisiteId === "update-files" && route.edge.dependentId.startsWith("platform-"));
      expect(longRoutes).toHaveLength(8);
      const crossings = longRoutes.flatMap(route => route.segments
         .filter(segment => segment.p0.y === segment.p3.y)
         .map(segment => `${segment.p0.x},${segment.p0.y},${segment.p3.x},${segment.p3.y}`));
      expect(new Set(crossings).size).toBeLessThan(crossings.length);
      assertRoutesClear(layout);
   });

   it("keeps compact multi-rank coordinates deterministic when dependency order reverses", () => {
      const base = sparseLongEdgeSteps([0, 1, 2, 3, 4, 5, 6, 7]);
      const downstream = [s("cook", ["platform-0", "platform-1"]), s("package", ["cook", "update-files"]), ...base];
      const reversed = downstream.map(step => ({ ...step, inputDependencies: [...(step.inputDependencies ?? [])].reverse() })).reverse();
      const first = layoutDependencyGraph(modelFor(downstream));
      const second = layoutDependencyGraph(modelFor(reversed));
      for (const component of new Set([...first.nodes.values()].map(node => node.component))) {
         const componentNodes = [...first.nodes.values()].filter(node => node.component === component);
         const counts = new Map<number, number>();
         componentNodes.forEach(node => counts.set(node.rank, (counts.get(node.rank) ?? 0) + 1));
         const expectedHeight = 32 + (Math.max(...counts.values()) - 1) * 48;
         const top = Math.min(...componentNodes.map(node => node.y));
         const bottom = Math.max(...componentNodes.map(node => node.y + node.height));
         expect(bottom - top).toBe(expectedHeight);
      }
      expect(positions(first)).toEqual(positions(second));
      expect(first.routes.map(route => [route.edge.key, route.path])).toEqual(second.routes.map(route => [route.edge.key, route.path]));
   });

   it("uses deterministic cubic routes with horizontal endpoint tangents", () => {
      const layout = layoutDependencyGraph(modelFor([s("a"), s("b", ["a"]), s("c", ["b"])]));
      expect(layout.routes.every(route => route.segments.length > 0 && route.path.includes("C"))).toBe(true);
      for (const segment of layout.routes.flatMap(route => route.segments)) {
         expect(segment.p1.y).toBe(segment.p0.y);
         expect(segment.p2.y).toBe(segment.p3.y);
      }
      const reversed = layoutDependencyGraph(modelFor([s("c", ["b"]), s("a"), s("b", ["a"])]));
      expect(positions(layout)).toEqual(positions(reversed));
   });

   it("keeps disconnected and cyclic graphs finite and stable regardless of response order", () => {
      const steps = [s("z"), s("a"), s("b", ["a"]), s("c", ["b", "c"])];
      const first = layoutDependencyGraph(modelFor(steps));
      const second = layoutDependencyGraph(modelFor([...steps].reverse()));
      expect(positions(first)).toEqual(positions(second));
      expect(first.cycleComponents).toEqual([["c"]]);
      expect([...first.nodes.values()].every(node => Number.isFinite(node.x) && Number.isFinite(node.y))).toBe(true);
   });

   it("packs local isolates below the largest connected root without synthetic topology", () => {
      const layout = layoutDependencyGraph(modelFor([s("root"), s("child", ["root"]), s("check-a"), s("check-b")]));
      const root = layout.nodes.get("root")!;
      expect(layout.nodes.get("check-a")!.x).toBe(0);
      expect(layout.nodes.get("check-b")!.x).toBe(0);
      expect(layout.nodes.get("check-b")!.y - layout.nodes.get("check-a")!.y).toBe(48);
      expect(layout.nodes.get("check-a")!.y).toBe(root.y + 48);
      expect(layout.nodes.get("check-a")!.component).not.toBe(layout.nodes.get("check-b")!.component);
      expect(layout.routes).toHaveLength(1);
      expect(layout.waypoints).toHaveLength(0);
   });

   it("uses one compact first-column stack when every node is isolated", () => {
      const layout = layoutDependencyGraph(modelFor([s("z"), s("a"), s("m")]));
      const nodes = ["a", "m", "z"].map(id => layout.nodes.get(id)!);
      expect(nodes.map(node => node.x)).toEqual([0, 0, 0]);
      expect(nodes.slice(1).map((node, index) => node.y - nodes[index].y)).toEqual([48, 48]);
      expect(layout.routes).toHaveLength(0);
   });

   it("filters supplied node IDs and local edges before packing isolates", () => {
      const model = modelFor([s("root"), s("child", ["root"]), s("outside-root"), s("outside-child", ["outside-root"]), s("check")]);
      const layout = layoutDependencyGraph(model, ["root", "child", "check"], model.edges);
      expect([...layout.nodes.keys()].sort()).toEqual(["check", "child", "root"]);
      expect(layout.routes.map(route => route.edge.key)).toEqual(["root\u0000child\u0000required-input"]);
      expect(layout.nodes.get("check")!.component).not.toBe(layout.nodes.get("root")!.component);
      expect(layout.nodes.get("check")!.x).toBe(layout.nodes.get("root")!.x);
      expect(layout.nodes.get("check")!.y).toBe(layout.nodes.get("root")!.y + 48);
   });

   it("selects the largest edge-bearing component and keeps tied duplicate names stable", () => {
      const named = (id: string, name: string, deps: string[] = []) => ({ ...s(id, deps), name });
      const steps = [
         named("tie-a", "same"), named("tie-b", "same", ["tie-a"]),
         named("largest-a", "same"), named("largest-b", "same", ["largest-a"]), named("largest-c", "same", ["largest-b"]),
         named("isolate", "same"),
      ];
      const first = layoutDependencyGraph(modelFor(steps));
      const second = layoutDependencyGraph(modelFor([...steps].reverse()));
      expect(first.nodes.get("isolate")!.x).toBe(0);
      expect(first.nodes.get("isolate")!.y).toBe(first.nodes.get("largest-a")!.y + 48);
      expect(first.nodes.get("isolate")!.component).not.toBe(first.nodes.get("largest-a")!.component);
      expect(positions(first)).toEqual(positions(second));
   });

   it("packs isolates with cycle hulls and clears later edge-bearing components", () => {
      const layout = layoutDependencyGraph(modelFor([
         s("a-cycle-a", ["a-cycle-b"]), s("a-cycle-b", ["a-cycle-a"]), s("b-isolate"),
         s("z-loop", ["z-loop"]), s("z-root"), s("z-child", ["z-root"]),
      ]));
      const mainComponent = layout.nodes.get("a-cycle-a")!.component;
      const mainNodes = [...layout.nodes.values()].filter(node => node.component === mainComponent || node.id === "b-isolate");
      const laterNodes = [...layout.nodes.values()].filter(node => ["z-loop", "z-root", "z-child"].includes(node.id));
      const routeBounds = (nodes: typeof mainNodes) => layout.routes
         .filter(route => nodes.some(node => node.id === route.edge.prerequisiteId))
         .map(route => route.bounds);
      const mainMax = Math.max(
         ...mainNodes.map(node => node.y + node.height),
         ...routeBounds(mainNodes).map(bounds => bounds.y + bounds.height));
      const laterMin = Math.min(...laterNodes.map(node => node.y), ...routeBounds(laterNodes).map(bounds => bounds.y));
      expect(layout.nodes.get("b-isolate")!.component).not.toBe(layout.nodes.get("a-cycle-a")!.component);
      expect(layout.nodes.get("b-isolate")!.y).toBeGreaterThan(layout.nodes.get("a-cycle-a")!.y);
      expect(layout.cycleComponents).toContainEqual(["a-cycle-a", "a-cycle-b"]);
      expect(layout.routes.some(route => route.edge.prerequisiteId === "z-loop" && route.edge.dependentId === "z-loop")).toBe(true);
      expect(laterMin - mainMax).toBeGreaterThanOrEqual(48);
      assertRoutesClear(layout);
   });

   it("packs a broad isolated scope in stable first-column order", () => {
      const steps = Array.from({ length: 1200 }, (_, index) => s(`isolated-${index}`));
      const layout = layoutDependencyGraph(modelFor([...steps].reverse()));
      const nodes = [...layout.nodes.values()];
      expect(nodes).toHaveLength(1200);
      expect(nodes.every(node => node.x === 0 && Number.isFinite(node.y))).toBe(true);
      expect(nodes.slice(1).every((node, index) => node.y - nodes[index].y === 48)).toBe(true);
      expect(layout.routes).toHaveLength(0);
   });

   it("keeps bounds finite for a long multi-segment route", () => {
      const length = 3000;
      const steps = Array.from({ length }, (_, index) => s(`route-${index}`, index ? [`route-${index - 1}`] : []));
      steps.push(s("route-terminal", ["route-0", "route-2999"]));
      const layout = layoutDependencyGraph(modelFor(steps));
      const route = routeBetween(layout, "route-0", "route-terminal")!;
      expect(route.segments.length).toBeGreaterThan(1000);
      expect(route.bounds).toEqual(expect.objectContaining({ x: expect.any(Number), y: expect.any(Number) }));
      expect(Object.values(route.bounds).every(Number.isFinite)).toBe(true);
   });

   it("culls node DOM of a large layout to the visible area but keeps selected and focused nodes", () => {
      const steps = Array.from({ length: 1200 }, (_, index) => s(`n${index}`, index ? [`n${index - 1}`] : []));
      const layout = layoutDependencyGraph(modelFor(steps));
      expect(layout.nodes.size).toBe(1200);
      const visible = visibleGraphNodes(layout, { x: 1000, y: 0, width: 600, height: 400 }, 0);
      expect(visible.map(node => node.id).sort()).toEqual(["n2", "n3"]);
      const kept = visibleGraphNodes(layout, { x: 1000, y: 0, width: 600, height: 400 }, 0, ["n1198", "n1199"]);
      expect(kept.map(node => node.id).sort()).toEqual(["n1198", "n1199", "n2", "n3"]);
      expect(visibleGraphNodes(layout, { x: 1000, y: 0, width: 600, height: 400 }, 1000).length).toBeGreaterThan(visible.length);
   });

   it("renders every node of a layout below the culling threshold", () => {
      const layout = layoutDependencyGraph(modelFor([s("a"), s("b", ["a"])]));
      expect(visibleGraphNodes(layout, { x: 50000, y: 50000, width: 10, height: 10 }, 0).map(node => node.id).sort()).toEqual(["a", "b"]);
   });

   it("rejects a known intersecting cubic after adaptive flattening", () => {
      const segment = {
         p0: { x: -5000, y: 22 },
         p1: { x: 28333 + 1 / 3, y: 22 },
         p2: { x: 61666 + 2 / 3, y: 22 },
         p3: { x: 95000, y: 22 },
      };
      const points = flattenGraphCubic(segment);
      const node = { x: 0, y: 0, width: 208, height: 32 };
      expect(points.some((point, index) => index > 0 && graphSegmentIntersectsRect(points[index - 1], point, node, 2))).toBe(true);
   });

   it("materializes bounded skipped-rank waypoints in route ordering", () => {
      const layout = layoutDependencyGraph(modelFor([s("a"), s("b", ["a"]), s("c", ["b"]), s("d", ["a", "c"])]));
      const route = routeBetween(layout, "a", "d")!;
      expect(layout.waypoints.length).toBe(2);
      expect(route.path).toContain(`${layout.waypoints[0].x}`);
      expect(layout.waypoints.map(waypoint => waypoint.rank)).toEqual([1, 2]);
   });

   it("routes cap-excess skipped edges outside the bounded waypoint index", () => {
      const length = GRAPH_WAYPOINT_CAP + 3;
      const steps = Array.from({ length }, (_, index) => s(`n${index}`, index ? [`n${index - 1}`] : []));
      steps.push(s("terminal", [`n${length - 1}`, "n0"]));
      const layout = layoutDependencyGraph(modelFor(steps));
      expect(layout.waypoints.length).toBe(0);
      expect(routeBetween(layout, "n0", "terminal")?.segments.length).toBeGreaterThan(4);
   });

   it("enforces the waypoint cap across disconnected components", () => {
      const componentLength = Math.floor(GRAPH_WAYPOINT_CAP / 2) + 2;
      const makeComponent = (prefix: string) => {
         const steps = Array.from({ length: componentLength }, (_, index) =>
            s(`${prefix}-${index}`, index ? [`${prefix}-${index - 1}`] : []));
         steps.push(s(`${prefix}-terminal`, [`${prefix}-0`, `${prefix}-${componentLength - 1}`]));
         return steps;
      };
      const layout = layoutDependencyGraph(modelFor([...makeComponent("a"), ...makeComponent("b")]));
      const firstLongRoute = routeBetween(layout, "a-0", "a-terminal")!;
      const laterLongRoute = routeBetween(layout, "b-0", "b-terminal")!;
      expect(layout.waypoints.length).toBe(componentLength - 1);
      expect(layout.waypoints.length).toBeLessThanOrEqual(GRAPH_WAYPOINT_CAP);
      expect(firstLongRoute.segments.length).toBeGreaterThan(1000);
      expect(laterLongRoute.segments.length).toBe(5);
   });

   it("records bounded work for many disconnected two-node components", () => {
      const componentCount = 1200;
      const steps = Array.from({ length: componentCount }, (_, index) =>
         [s(`isolated-a${index}`), s(`isolated-b${index}`, [`isolated-a${index}`])]).flat();
      const started = performance.now();
      const layout = layoutDependencyGraph(modelFor(steps));
      const duration = performance.now() - started;
      console.info(`disconnected dependency layout: ${duration.toFixed(1)}ms `
         + `(${layout.nodes.size} nodes, ${layout.routes.length} routes, ${componentCount} components)`);
      expect(layout.nodes.size).toBe(componentCount * 2);
      expect(layout.routes.length).toBe(componentCount);
      expect([...layout.nodes.values()].every(node => Number.isFinite(node.x) && Number.isFinite(node.y))).toBe(true);
   });

   it("records measured duration for a wide two-node-per-rank layout", () => {
      const steps = Array.from({ length: 1200 }, (_, index) => {
         const previous = index ? [`a${index - 1}`, `b${index - 1}`] : [];
         return [s(`a${index}`, previous), s(`b${index}`, previous)];
      }).flat();
      const started = performance.now();
      const layout = layoutDependencyGraph(modelFor(steps));
      const duration = performance.now() - started;
      console.info(`wide dependency layout: ${duration.toFixed(1)}ms (${layout.nodes.size} nodes, ${layout.routes.length} routes)`);
      expect(layout.nodes.size).toBe(2400);
      expect(layout.routes.length).toBeGreaterThan(1200);
      expect(layout.nodes.get("a1199")?.rank).toBe(1199);
   });

   it("routes self-loops outside the node body", () => {
      const layout = layoutDependencyGraph(modelFor([s("a", ["a"])]));
      const route = layout.routes[0];
      const points = route.path.match(/[-+]?\d*\.?\d+/g)!.map(Number);
      expect(points.length % 2).toBe(0);
      expect(points.every(Number.isFinite)).toBe(true);
      const node = layout.nodes.get("a")!;
      for (let index = 0; index + 3 < points.length; index += 2) {
         const x1 = points[index];
         const y1 = points[index + 1];
         const x2 = points[index + 2];
         const y2 = points[index + 3];
         const mx = (x1 + x2) / 2;
         const my = (y1 + y2) / 2;
         expect(mx > node.x && mx < node.x + node.width && my > node.y && my < node.y + node.height).toBe(false);
      }
   });

   it("routes cyclic lower-row loops and every orthogonal segment outside node rectangles", () => {
      const layout = layoutDependencyGraph(modelFor([
         s("a", ["b"]),
         { ...s("b", ["a", "b"]), optionalInputDependencies: ["b"], orderDependencies: ["b"] },
      ]));
      const a = layout.nodes.get("a")!;
      const b = layout.nodes.get("b")!;
      expect(a.rank).toBe(b.rank);
      expect(b.y).toBeGreaterThan(a.y);
      expect(layout.cycleComponents).toContainEqual(["a", "b"]);
      assertRoutesClear(layout);
   });

   it("packs complete route bounds and translates shared cubic endpoints once", () => {
      const layout = layoutDependencyGraph(modelFor([s("a", ["a"]), s("z", ["z"])]));
      const first = [...layout.nodes.values()].filter(node => node.component === 0);
      const second = [...layout.nodes.values()].filter(node => node.component === 1);
      const boundsFrom = (id: string) => layout.routes.filter(route => route.edge.prerequisiteId === id).map(route => route.bounds);
      const firstMax = Math.max(...first.map(node => node.y + node.height), ...boundsFrom("a").map(bounds => bounds.y + bounds.height));
      const secondMin = Math.min(...second.map(node => node.y), ...boundsFrom("z").map(bounds => bounds.y));
      expect(secondMin - firstMax).toBeGreaterThanOrEqual(48);
      const loop = layout.routes[0];
      expect(loop.segments[0].p3).not.toBe(loop.segments[1].p0);
      expect(loop.segments.every(segment => Number.isFinite(segment.p0.y))).toBe(true);
   });

   it("fits bounds without zooming in beyond the maximum scale", () => {
      const oneNode = fitGraph({ x: 0, y: 0, width: 220, height: 72 }, { width: 600, height: 280 });
      expect(oneNode.x).toBeGreaterThanOrEqual(24);
      expect(oneNode.y).toBeGreaterThanOrEqual(24);
      const transform = fitGraph({ x: 0, y: 0, width: 1000, height: 500 }, { width: 500, height: 300 });
      expect(transform.k).toBeLessThanOrEqual(1);
      const tinyFit = fitGraph({ x: 0, y: 0, width: 500000, height: 500000 }, { width: 900, height: 400 });
      expect(tinyFit.k).toBeLessThan(.001);
      expect(oneNode.k).toBe(1);
   });
});
