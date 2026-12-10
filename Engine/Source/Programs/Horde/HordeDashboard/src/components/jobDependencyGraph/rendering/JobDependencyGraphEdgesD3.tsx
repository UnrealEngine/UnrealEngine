// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { select } from "d3";
import React, { useLayoutEffect, useMemo, useRef } from "react";
import type { GraphCamera, GraphRect, GraphRoute, GraphViewport } from "../layout/GraphLayoutTypes";
import {
   dashForKind, EDGE_BASE_OPACITY, edgeMembership, EdgeEmphasisMode,
   EmphasisEdgeDepth, GraphEdgePalette, NODE_OUTLINE_THICKNESS, OutlineNode,
} from "./GraphEdgeStyle";
import { EDGE_VIEWPORT_MARGIN, graphEdgeViewport, GraphEdgeViewport } from "./GraphEdgeViewport";

export type JobDependencyGraphEdgesD3Props = {
   routes: readonly GraphRoute[];
   /** Bounds of the complete layout, including every routed curve. */
   bounds?: GraphRect;
   emphasisMode?: EdgeEmphasisMode;
   emphasisEdgeKeys?: ReadonlySet<string>;
   /** When set, chain edges are colored by their distance from the anchor. */
   emphasisEdgeDepths?: ReadonlyMap<string, EmphasisEdgeDepth>;
   /** Chain nodes to outline. Memoize it: a new array rebuilds the outlines. */
   outlineNodes?: readonly OutlineNode[];
   palette: GraphEdgePalette;
   viewport: GraphViewport;
   camera: GraphCamera;
};

type DisplayRoute = { route: GraphRoute; membership: number };
type RetainedEmphasis = {
   routes: readonly GraphRoute[];
   edgeKeys?: ReadonlySet<string>;
   edgeDepths?: ReadonlyMap<string, EmphasisEdgeDepth>;
   version: number;
};

/**
 * Visual-only edge layers. React owns the three SVG containers and the camera transform; D3 owns the paths inside
 * them, so panning never reconciles thousands of paths. Ordinary edges, the emphasized chain and chain outlines are
 * separate composited layers: hiding the chain keeps it rasterized for the next hover, and culling node DOM never
 * invalidates edge rasterization.
 *
 * Scaling uses the SVG viewBox with inverse stroke widths instead of vector-effect="non-scaling-stroke", which forces
 * expensive repaints on every pan. Each layer is clipped to the viewport plus a fixed overscan: unclipped promoted
 * layers grow with the graph and can make Chrome drop the modal at high zoom.
 */
export const JobDependencyGraphEdgesD3 = React.memo(function JobDependencyGraphEdgesD3(props: JobDependencyGraphEdgesD3Props) {
   const { routes, bounds, emphasisMode = "none", emphasisEdgeKeys, emphasisEdgeDepths, outlineNodes, palette, camera, viewport } = props;
   const k = camera.k;
   const baseRef = useRef<SVGGElement>(null);
   const emphasisRef = useRef<SVGGElement>(null);
   const outlineRef = useRef<SVGGElement>(null);
   const retainedRef = useRef<RetainedEmphasis>();
   const styledRef = useRef<{ version: number; mode: EdgeEmphasisMode; k: number; palette: GraphEdgePalette }>();

   // The raster window only moves when panning would otherwise expose its clipped edge.
   const committedWindowRef = useRef<GraphEdgeViewport>();
   const edgeWindow = graphEdgeViewport(camera, viewport, committedWindowRef.current, bounds);
   useLayoutEffect(() => { committedWindowRef.current = edgeWindow; }, [edgeWindow]);

   const baseRoutes = useMemo<DisplayRoute[]>(() => routes.map(route => ({ route, membership: 0 })), [routes]);

   useLayoutEffect(() => {
      select(baseRef.current).selectAll<SVGPathElement, DisplayRoute>("path")
         .data(baseRoutes, entry => entry.route.edge.key).join("path")
         .attr("data-dependency-edge", entry => entry.route.edge.key)
         .attr("d", entry => entry.route.path);
   }, [baseRoutes]);

   useLayoutEffect(() => {
      select(baseRef.current).selectAll<SVGPathElement, DisplayRoute>("path")
         .attr("stroke-dasharray", entry => dash(entry, k))
         .attr("stroke", palette.text).attr("stroke-width", 1.5 / k)
         .attr("opacity", EDGE_BASE_OPACITY);
   }, [baseRoutes, k, palette.text]);

   useLayoutEffect(() => {
      // Rebuild the chain only for a different layout or a different chain. While hidden, keep the last chain so
      // hovering the same node again doesn't rasterize it from scratch.
      const retained = retainedRef.current;
      const sameMembership = !!retained
         && sameKeys(retained.edgeKeys, emphasisEdgeKeys)
         && sameDepths(retained.edgeDepths, emphasisEdgeDepths);
      const sameChain = !!retained && retained.routes === routes && (emphasisMode === "none" || sameMembership);
      if (!sameChain) {
         const highlighted = routes.filter(route => emphasisEdgeKeys?.has(route.edge.key))
            .map(route => ({ route, membership: edgeMembership(emphasisEdgeDepths?.get(route.edge.key)) }));
         const groups = select(emphasisRef.current).selectAll<SVGGElement, DisplayRoute>("g")
            .data(highlighted, entry => entry.route.edge.key).join(enter => {
               const group = enter.append("g");
               group.append("path").attr("data-dependency-edge-casing", "true");
               group.append("path").attr("data-dependency-edge-active", "true");
               return group;
            });
         // Casing then core for each route: putting every casing behind every core loses the separation
         // between crossing routes in dense chains.
         for (const selector of ["[data-dependency-edge-casing]", "[data-dependency-edge-active]"]) {
            groups.select<SVGPathElement>(selector)
               .attr("data-dependency-edge", entry => entry.route.edge.key).attr("d", entry => entry.route.path);
         }
         retainedRef.current = {
            routes,
            edgeKeys: emphasisEdgeKeys,
            edgeDepths: emphasisEdgeDepths,
            version: (retained?.version ?? 0) + 1,
         };
      }

      const version = retainedRef.current!.version;
      const styled = styledRef.current;
      const alreadyStyled = !!styled
         && styled.version === version
         && styled.mode === emphasisMode
         && styled.k === k
         && styled.palette === palette;
      if (emphasisMode === "none" || alreadyStyled) {
         return;
      }
      styledRef.current = { version, mode: emphasisMode, k, palette };
      const colored = (entry: DisplayRoute) => entry.membership > 1;
      select(emphasisRef.current).selectAll<SVGPathElement, DisplayRoute>("[data-dependency-edge-casing]")
         .attr("stroke", entry => colored(entry) ? palette.casing : palette.background)
         .attr("stroke-width", entry => (colored(entry) ? 5 : 7) / k)
         .attr("stroke-dasharray", entry => colored(entry) ? dash(entry, k) : null)
         .attr("opacity", entry => colored(entry) ? 1 : emphasisMode === "selected" ? 0 : .95);
      select(emphasisRef.current).selectAll<SVGPathElement, DisplayRoute>("[data-dependency-edge-active]")
         .attr("stroke", entry => colored(entry) ? palette.depthColors[entry.membership - 2] : palette.accent)
         .attr("stroke-width", entry => (colored(entry) ? 3 : emphasisMode === "selected" ? 1.5 : 2.5) / k)
         .attr("stroke-dasharray", entry => dash(entry, k));
   }, [routes, emphasisEdgeKeys, emphasisEdgeDepths, emphasisMode, k, palette]);

   useLayoutEffect(() => {
      select(outlineRef.current).selectAll<SVGRectElement, OutlineNode>("rect")
         .data(outlineNodes ? [...outlineNodes] : [], node => node.id).join("rect")
         .attr("data-dependency-chain-outline", node => node.id)
         .attr("x", node => node.x).attr("y", node => node.y)
         .attr("width", node => node.width).attr("height", node => node.height).attr("rx", 5)
         // The node's own fill covers the inner half of the stroke, leaving an exterior ring.
         .attr("stroke", palette.accent).attr("stroke-width", 2 * NODE_OUTLINE_THICKNESS / k);
   }, [outlineNodes, k, palette.accent]);

   const viewBox = [-edgeWindow.x - EDGE_VIEWPORT_MARGIN, -edgeWindow.y - EDGE_VIEWPORT_MARGIN, edgeWindow.width, edgeWindow.height]
      .map(value => value / k).join(" ");
   const layer = (name: string, opacity: number, children: React.ReactNode) => <svg
      data-dependency-edge-layer={name}
      width={edgeWindow.width}
      height={edgeWindow.height}
      viewBox={viewBox}
      preserveAspectRatio="none"
      focusable="false"
      fill="none"
      strokeLinejoin="round"
      style={{
         position: "absolute", left: 0, top: 0, overflow: "hidden", opacity, transformOrigin: "0 0", willChange: "transform, opacity",
         transform: `translate(${camera.x - edgeWindow.x - EDGE_VIEWPORT_MARGIN}px, ${camera.y - edgeWindow.y - EDGE_VIEWPORT_MARGIN}px)`,
      }}
   >{children}</svg>;

   return <div
      data-dependency-edge-svg="true"
      aria-hidden="true"
      style={{ position: "absolute", inset: 0, pointerEvents: "none", overflow: "hidden" }}
   >
      {layer("base", emphasisMode === "selected" ? 0 : 1, <g ref={baseRef} />)}
      {layer("emphasis", emphasisMode === "none" ? 0 : 1, <g ref={emphasisRef} />)}
      {layer("outlines", emphasisMode !== "none" && outlineNodes?.length ? 1 : 0, <g ref={outlineRef} />)}
   </div>;
});

function dash(entry: DisplayRoute, scale: number): string | null {
   return dashForKind[entry.route.edge.kind].map(length => length / scale).join(" ") || null;
}

function sameKeys(first?: ReadonlySet<string>, second?: ReadonlySet<string>): boolean {
   if (first === second) {
      return true;
   }
   if (!first || !second || first.size !== second.size) {
      return false;
   }
   for (const key of first) {
      if (!second.has(key)) {
         return false;
      }
   }
   return true;
}

function sameDepths(first?: ReadonlyMap<string, EmphasisEdgeDepth>, second?: ReadonlyMap<string, EmphasisEdgeDepth>): boolean {
   if (first === second) {
      return true;
   }
   if (!first || !second || first.size !== second.size) {
      return false;
   }
   for (const [key, value] of first) {
      if (edgeMembership(second.get(key)) !== edgeMembership(value)) {
         return false;
      }
   }
   return true;
}
