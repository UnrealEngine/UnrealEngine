// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { DependencyKind } from "../model/DependencyEdges";
import type { DependencyEdgeDepth } from "../model/JobDependencyGraphModel";
import type { GraphRect } from "../layout/GraphLayoutTypes";

/** Ten-color ruler for "color chain by depth"; depths beyond it use the last color. */
export const EDGE_DEPTH_COLORS = [
   "#7000FF", "#D500F9", "#00E5FF", "#0066FF", "#00D6A4",
   "#00FF38", "#99FF00", "#FFE600", "#FF8000", "#FF2424",
] as const;
export const EDGE_DEPTH_COLOR_COUNT = EDGE_DEPTH_COLORS.length;
export const LIGHT_DEPTH_CASING = "#11141A";
export const DARK_DEPTH_CASING = "#05070B";

export type GraphEdgePalette = { text: string; background: string; accent: string; casing: string; depthColors: readonly string[] };

/** "selected" shows only the chain; "hover" overlays the chain on the ordinary edges. */
export type EdgeEmphasisMode = "none" | "hover" | "selected";
export type EmphasisEdgeDepth = Pick<DependencyEdgeDepth, "depth">;
export type OutlineNode = GraphRect & { id: string };

/** Dash lengths in CSS pixels, independent of camera scale and DPR. */
export const dashForKind: Record<DependencyKind, number[]> = {
   "required-input": [],
   "optional-input": [8, 4],
   order: [4, 4],
};
export const EDGE_BASE_OPACITY = .65;
export const NODE_OUTLINE_THICKNESS = 3;

/** 0 is ordinary, 1 is accent, 2–11 select a depth-ruler color. */
export function edgeMembership(depth?: EmphasisEdgeDepth): number {
   return depth && Number.isFinite(depth.depth)
      ? 1 + Math.min(EDGE_DEPTH_COLOR_COUNT, Math.max(1, Math.floor(depth.depth)))
      : 1;
}
