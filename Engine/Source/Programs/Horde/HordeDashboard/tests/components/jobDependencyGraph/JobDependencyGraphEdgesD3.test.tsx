// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// @vitest-environment jsdom

import React from "react";
import { act } from "react-dom/test-utils";
import { createRoot, Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import {
   JobDependencyGraphEdgesD3,
   JobDependencyGraphEdgesD3Props,
} from "../../../src/components/jobDependencyGraph/rendering/JobDependencyGraphEdgesD3";
import { EDGE_DEPTH_COLORS, edgeMembership } from "../../../src/components/jobDependencyGraph/rendering/GraphEdgeStyle";
import { GraphRoute } from "../../../src/components/jobDependencyGraph/layout/GraphLayoutTypes";
import { EDGE_VIEWPORT_MARGIN } from "../../../src/components/jobDependencyGraph/rendering/GraphEdgeViewport";
import { activeEdges, baseEdges, edgeColors } from "./graphEdgeTestUtils";

function route(key: string, kind: GraphRoute["edge"]["kind"] = "required-input", x = 10): GraphRoute {
   return { edge: { key, prerequisiteId: "a", dependentId: "b", kind }, segments: [],
      path: `M ${x} 0 C ${x + 20} 0 ${x + 60} 60 ${x + 80} 60`, bounds: { x, y: 0, width: 80, height: 60 } };
}
const props: JobDependencyGraphEdgesD3Props = {
   routes: [route("required"), route("optional", "optional-input"), route("order", "order")],
   palette: { text: "#201f1e", background: "#ffffff", accent: "#0078d4", casing: "#11141A", depthColors: EDGE_DEPTH_COLORS },
   viewport: { width: 800, height: 500 }, camera: { x: 0, y: 0, k: 1 },
};
let root: Root;
let host: HTMLDivElement;
function render(changes: Partial<JobDependencyGraphEdgesD3Props> = {}) {
   act(() => root.render(<JobDependencyGraphEdgesD3 {...props} {...changes} />));
}
function layer(name: string) {
   return host.querySelector<SVGSVGElement>(`[data-dependency-edge-layer='${name}']`)!;
}
function observe() {
   const observer = new MutationObserver(() => undefined);
   for (const g of host.querySelectorAll("svg > g")) {
      observer.observe(g, { subtree: true, attributes: true, childList: true });
   }
   return observer;
}
const selected = { emphasisMode: "selected" as const, emphasisEdgeKeys: new Set(["required", "optional"]) };

beforeEach(() => {
   (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
   host = document.createElement("div"); document.body.appendChild(host);
   root = createRoot(host);
});
afterEach(() => { act(() => root.unmount()); host.remove(); vi.restoreAllMocks(); });

describe("retained D3 edge layers", () => {
   it("uses exact layout paths in source order, without Canvas or WebGL", () => {
      const getContext = vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
      render();
      expect(baseEdges(host).map(edge => edge.getAttribute("d"))).toEqual(props.routes.map(route => route.path));
      expect(baseEdges(host).map(edge => edge.getAttribute("data-dependency-edge"))).toEqual(["required", "optional", "order"]);
      expect(getContext).not.toHaveBeenCalled();
      expect(host.querySelector("canvas, marker, [vector-effect]")).toBeNull();
      expect(baseEdges(host).every(edge => edge.getAttribute("opacity") === "0.65")).toBe(true);
   });

   it("is visual-only and leaves the event surface and accessibility to its owner", () => {
      render();
      const edges = host.querySelector<HTMLElement>("[data-dependency-edge-svg]")!;
      expect(edges.getAttribute("aria-hidden")).toBe("true");
      expect(edges.style.pointerEvents).toBe("none");
      expect([...host.querySelectorAll("svg")].every(svg => svg.getAttribute("focusable") === "false")).toBe(true);
      expect(host.querySelector("[tabindex], [role='button']")).toBeNull();
   });

   it("never changes path geometry, styling, membership or outline DOM on translation", () => {
      const nodes = [{ id: "a", x: 0, y: 0, width: 208, height: 32 }, { id: "b", x: 300, y: 0, width: 208, height: 32 }];
      const selection = { ...selected, outlineNodes: [nodes[1]] };
      render(selection);
      const observer = observe();
      const originals = baseEdges(host);
      render({ ...selection, camera: { x: -100, y: 40, k: 1 } });
      expect(observer.takeRecords()).toHaveLength(0);
      expect(baseEdges(host).every((edge, index) => edge === originals[index])).toBe(true);
      expect(layer("base").style.transform).toBe(`translate(${-100 - EDGE_VIEWPORT_MARGIN}px, ${40 - EDGE_VIEWPORT_MARGIN}px)`);
      expect(layer("emphasis").style.transform).toBe(layer("base").style.transform);
      observer.disconnect();
   });

   it("keeps stroke widths, dependency dashes and outlines constant in CSS pixels on zoom", () => {
      render({ camera: { x: 12, y: 4, k: .25 } });
      expect(layer("base").getAttribute("viewBox")?.split(" ").map(Number)).toEqual([
         -(12 + EDGE_VIEWPORT_MARGIN) / .25, -(4 + EDGE_VIEWPORT_MARGIN) / .25,
         (800 + 2 * EDGE_VIEWPORT_MARGIN) / .25, (500 + 2 * EDGE_VIEWPORT_MARGIN) / .25,
      ]);
      expect(baseEdges(host).map(edge => edge.getAttribute("stroke-dasharray"))).toEqual([null, "32 16", "16 16"]);
      expect(baseEdges(host).every(edge => Number(edge.getAttribute("stroke-width")) * .25 === 1.5)).toBe(true);
      render({ ...selected, camera: { x: 12, y: 4, k: 2 }, outlineNodes: [{ id: "b", x: 20, y: 20, width: 208, height: 32 }] });
      expect(activeEdges(host).every(edge => Number(edge.getAttribute("stroke-width")) * 2 === 1.5)).toBe(true);
      expect(Number(host.querySelector("[data-dependency-chain-outline]")?.getAttribute("stroke-width")) * 2).toBe(6);
   });

   it("retains exact long routes even if both endpoints are outside the viewport", () => {
      render({ routes: [route("outside", "order", -10000)] });
      expect(baseEdges(host)).toHaveLength(1);
      expect(baseEdges(host)[0].getAttribute("d")).toContain("-10000");
   });

   it("hides ordinary edges for selection and uses the original blue without depth colors", () => {
      render(selected);
      expect(layer("base").style.opacity).toBe("0");
      expect(layer("emphasis").style.opacity).toBe("1");
      expect(edgeColors(host)).toEqual(["#0078d4", "#0078d4"]);
      expect(activeEdges(host).map(edge => edge.getAttribute("data-dependency-edge"))).toEqual(["required", "optional"]);
      const casings = [...host.querySelectorAll("path[data-dependency-edge-casing]")];
      expect(casings.every(edge => edge.getAttribute("opacity") === "0")).toBe(true);
   });

   it("adds hover over ordinary edges with an undashed background underlay", () => {
      render({ emphasisMode: "hover", emphasisEdgeKeys: new Set(["order"]) });
      expect(layer("base").style.opacity).toBe("1");
      const casing = host.querySelector("path[data-dependency-edge-casing]")!;
      expect(casing.getAttribute("stroke-dasharray")).toBeNull();
      expect(casing.getAttribute("stroke-width")).toBe("7");
      expect(activeEdges(host)[0].getAttribute("stroke-width")).toBe("2.5");
      expect(activeEdges(host)[0].getAttribute("stroke-dasharray")).toBe("4 4");
   });

   it("uses dash-matched near-black casing for the exact ten-color ruler", () => {
      const routes = Array.from({ length: 12 }, (_, index) => route(String(index + 1), "order"));
      render({ ...selected, routes, emphasisEdgeKeys: new Set(routes.map(route => route.edge.key)),
         emphasisEdgeDepths: new Map(routes.map((route, index) => [route.edge.key, { depth: index + 1 }])) });
      expect(activeEdges(host).map(edge => edge.getAttribute("stroke")))
         .toEqual([...EDGE_DEPTH_COLORS, EDGE_DEPTH_COLORS[9], EDGE_DEPTH_COLORS[9]]);
      expect(activeEdges(host).every(edge => edge.getAttribute("stroke-width") === "3")).toBe(true);
      for (const edge of activeEdges(host)) {
         expect(edge.previousElementSibling?.hasAttribute("data-dependency-edge-casing")).toBe(true);
         expect(edge.previousElementSibling?.getAttribute("d")).toBe(edge.getAttribute("d"));
      }
      expect([...host.querySelectorAll("path[data-dependency-edge-casing]")].every(edge =>
         edge.getAttribute("stroke") === "#11141A"
         && edge.getAttribute("stroke-width") === "5"
         && edge.getAttribute("stroke-dasharray") === "4 4")).toBe(true);
   });

   it("retains one chain on unhover/rehover without mutating the edge subtree", () => {
      const hover = { emphasisMode: "hover" as const, emphasisEdgeKeys: new Set(["order"]) };
      render(hover);
      const observer = observe();
      render();
      expect(layer("emphasis").style.opacity).toBe("0");
      render({ ...hover, emphasisEdgeKeys: new Set(["order"]) });
      expect(layer("emphasis").style.opacity).toBe("1");
      expect(observer.takeRecords()).toHaveLength(0);
      observer.disconnect();
   });

   it("does not expose a retained chain when the next anchor has no edges", () => {
      render(selected);
      render();
      render({ ...selected, emphasisEdgeKeys: new Set() });
      expect(activeEdges(host)).toHaveLength(0);
   });

   it("invalidates retained emphasis when the layout changes while hidden", () => {
      render(selected);
      render({ routes: [route("new")] });
      expect(activeEdges(host)).toHaveLength(0);
      render({ ...selected, routes: [route("new")], emphasisEdgeKeys: new Set(["new"]) });
      expect(activeEdges(host)[0].getAttribute("data-dependency-edge")).toBe("new");
      expect(activeEdges(host)[0].getAttribute("stroke")).toBe("#0078d4");
   });

   it("updates palette and sizing without replacing paths", () => {
      render(selected);
      const before = activeEdges(host);
      render({ ...selected, viewport: { width: 1024, height: 768 }, palette: { ...props.palette, accent: "#ff0000" } });
      expect(activeEdges(host).every((edge, index) => edge === before[index])).toBe(true);
      expect(edgeColors(host)).toEqual(["#ff0000", "#ff0000"]);
      expect(Number(layer("base").getAttribute("width"))).toBe(1024 + 2 * EDGE_VIEWPORT_MARGIN);
   });

   it("outlines the given chain nodes and hides outlines without emphasis", () => {
      const nodes = ["b", "c"].map((id, index) => ({ id, x: 220 * index, y: 0, width: 208, height: 32 }));
      render({ ...selected, outlineNodes: nodes });
      const outlines = [...host.querySelectorAll("[data-dependency-chain-outline]")];
      expect(outlines.map(rect => rect.getAttribute("data-dependency-chain-outline"))).toEqual(["b", "c"]);
      expect(layer("outlines").style.opacity).toBe("1");
      render({ ...selected, outlineNodes: [nodes[0]] });
      expect(host.querySelectorAll("[data-dependency-chain-outline]")).toHaveLength(1);
      render({ outlineNodes: [nodes[0]] });
      expect(layer("outlines").style.opacity).toBe("0");
   });

   it("keeps delimiter-containing edge keys distinct and never interprets server keys as markup", () => {
      const keys = ["a", "b", "a\u0001b", "<script>alert(1)</script>"];
      const routes = keys.map(key => route(key));
      render({ ...selected, routes, emphasisEdgeKeys: new Set(keys.slice(0, 2)) });
      expect(activeEdges(host)).toHaveLength(2);
      render({ ...selected, routes, emphasisEdgeKeys: new Set(keys.slice(2)) });
      expect(activeEdges(host).map(edge => edge.getAttribute("data-dependency-edge"))).toEqual(keys.slice(2));
      expect(host.querySelector("script")).toBeNull();
   });

   it("does not duplicate D3-owned DOM under StrictMode and releases it on unmount", () => {
      act(() => root.render(<React.StrictMode><JobDependencyGraphEdgesD3 {...props} {...selected} /></React.StrictMode>));
      expect(baseEdges(host)).toHaveLength(3);
      expect(activeEdges(host)).toHaveLength(2);
      act(() => root.render(null));
      expect(host.childElementCount).toBe(0);
   });

   it("clips composited surfaces to a bounded window and keeps exact node/edge alignment through rebases", () => {
      const cameras = [
         { x: 0, y: 0, k: .15 }, { x: 40, y: -60, k: .15 },
         { x: -14000, y: -4000, k: 2 }, { x: -13900, y: -3900, k: 2 },
         { x: -8000, y: 6000, k: 2 }, { x: 120, y: -35, k: .7 },
      ];
      render({ ...selected, camera: cameras[0] });
      const originals = baseEdges(host);
      for (const camera of cameras) {
         render({ ...selected, camera });
         for (const name of ["base", "emphasis", "outlines"]) {
            const svg = layer(name);
            expect(svg.style.overflow).toBe("hidden");
            const width = Number(svg.getAttribute("width"));
            const height = Number(svg.getAttribute("height"));
            expect(width).toBe(props.viewport.width + 2 * EDGE_VIEWPORT_MARGIN);
            expect(height).toBe(props.viewport.height + 2 * EDGE_VIEWPORT_MARGIN);
            const [x, y, w, h] = svg.getAttribute("viewBox")!.split(" ").map(Number);
            const [tx, ty] = svg.style.transform.match(/[-\d.]+/g)!.map(Number);
            expect(tx).toBeLessThanOrEqual(0);
            expect(ty).toBeLessThanOrEqual(0);
            expect(tx + width).toBeGreaterThanOrEqual(props.viewport.width);
            expect(ty + height).toBeGreaterThanOrEqual(props.viewport.height);
            for (const world of [0, 100, 9000]) {
               expect(tx + (world - x) * width / w).toBeCloseTo(camera.x + world * camera.k, 8);
               expect(ty + (world - y) * height / h).toBeCloseTo(camera.y + world * camera.k, 8);
            }
         }
         expect(baseEdges(host).every((edge, index) => edge === originals[index])).toBe(true);
      }
   });

   it("rebases before exposing a clipped edge without mutating retained route DOM", () => {
      render(selected);
      const before = layer("base").getAttribute("viewBox");
      const observer = observe();
      render({ ...selected, camera: { x: -200, y: 20, k: 1 } });
      expect(layer("base").getAttribute("viewBox")).toBe(before);
      render({ ...selected, camera: { x: -600, y: 20, k: 1 } });
      expect(layer("base").getAttribute("viewBox")).not.toBe(before);
      expect(layer("base").style.transform).toBe(`translate(${-EDGE_VIEWPORT_MARGIN}px, ${-EDGE_VIEWPORT_MARGIN}px)`);
      expect(observer.takeRecords()).toHaveLength(0);
      observer.disconnect();
   });

   it("keeps zero-size viewBoxes valid", () => {
      render({ viewport: { width: 0, height: 0 } });
      const margin = EDGE_VIEWPORT_MARGIN;
      expect(layer("base").getAttribute("viewBox")).toBe(`${-margin} ${-margin} ${2 * margin} ${2 * margin}`);
   });
});

const depthMemberships = [[1, 2], [2.9, 3], [0, 2], [-4, 2], [10, 11], [100, 11], [NaN, 1], [Infinity, 1]];
it.each(depthMemberships)("normalizes depth %s to membership %s", (depth, value) => {
   expect(edgeMembership({ depth })).toBe(value);
});
