// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { DependencyEdge } from "../model/DependencyEdges";

export const GRAPH_NODE_WIDTH = 208;
export const GRAPH_NODE_HEIGHT = 32;
export const GRAPH_RANK_GAP = 288;
export const GRAPH_ROW_GAP = 16;
export const GRAPH_COMPONENT_GAP = 48;
/** Upper bound on virtual nodes for rank-skipping edges; edges beyond it route around their component instead. */
export const GRAPH_WAYPOINT_CAP = 20000;
export const GRAPH_MAX_ZOOM = 2;

/** Everything the layout needs: node names (for deterministic ordering) and edges. */
export type LayoutGraph = {
   nodes: ReadonlyMap<string, { name: string }>;
   edges: readonly DependencyEdge[];
};

export type GraphPoint = {
   x: number;
   y: number;
};

export type GraphRect = GraphPoint & {
   width: number;
   height: number;
};

export type GraphCubicSegment = {
   p0: GraphPoint;
   p1: GraphPoint;
   p2: GraphPoint;
   p3: GraphPoint;
};

export type GraphLayoutNode = {
   id: string;
   x: number;
   y: number;
   width: number;
   height: number;
   component: number;
   rank: number;
   cycle: boolean;
};

export type GraphRoute = {
   edge: DependencyEdge;
   segments: GraphCubicSegment[];
   path: string;
   bounds: GraphRect;
};

export type GraphWaypoint = {
   id: string;
   edgeKey: string;
   rank: number;
   x: number;
   y: number;
};

export type DependencyGraphLayout = {
   nodes: Map<string, GraphLayoutNode>;
   routes: GraphRoute[];
   waypoints: GraphWaypoint[];
   bounds: GraphRect;
   cycleComponents: string[][];
};

export type GraphViewport = {
   width: number;
   height: number;
};

/** Screen = world * k + (x, y). */
export type GraphCamera = {
   x: number;
   y: number;
   k: number;
};
