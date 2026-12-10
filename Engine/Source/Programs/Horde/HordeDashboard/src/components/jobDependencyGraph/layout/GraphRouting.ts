// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { DependencyEdge } from "../model/DependencyEdges";
import {
   GRAPH_NODE_WIDTH,
   GraphCubicSegment,
   GraphLayoutNode,
   GraphPoint,
   GraphRect,
   GraphRoute,
} from "./GraphLayoutTypes";

const ROUTE_STUB_LENGTH = 12;
const ROUTE_RAIL_OFFSET = 24;

export type GraphRouteOptions = {
   componentTop: number;
   componentBottom: number;
   exterior?: boolean;
   waypoints?: GraphPoint[];
};

function cubicSegment(start: GraphPoint, end: GraphPoint): GraphCubicSegment {
   const controlOffset = (end.x - start.x) * 0.42;

   // Segments are translated independently while components are packed.
   // Separate endpoint objects prevent a shared point from moving twice.
   return {
      p0: { ...start },
      p1: { x: start.x + controlOffset, y: start.y },
      p2: { x: end.x - controlOffset, y: end.y },
      p3: { ...end },
   };
}

export function routePath(segments: GraphCubicSegment[]): string {
   if (!segments.length) {
      return "";
   }

   const first = segments[0];
   const curves = segments
      .map(segment => ` C ${segment.p1.x} ${segment.p1.y} ${segment.p2.x} ${segment.p2.y} ${segment.p3.x} ${segment.p3.y}`)
      .join("");

   return `M ${first.p0.x} ${first.p0.y}${curves}`;
}

export function routeBounds(segments: GraphCubicSegment[]): GraphRect {
   if (!segments.length) {
      return { x: -3, y: -3, width: 6, height: 6 };
   }

   let minX = Infinity;
   let minY = Infinity;
   let maxX = -Infinity;
   let maxY = -Infinity;

   const include = (point: GraphPoint) => {
      minX = Math.min(minX, point.x);
      minY = Math.min(minY, point.y);
      maxX = Math.max(maxX, point.x);
      maxY = Math.max(maxY, point.y);
   };

   for (const segment of segments) {
      include(segment.p0);
      include(segment.p1);
      include(segment.p2);
      include(segment.p3);
   }

   return {
      x: minX - 3,
      y: minY - 3,
      width: maxX - minX + 6,
      height: maxY - minY + 6,
   };
}

/** Builds a routed dependency using interior waypoints or an exterior fallback rail. */
export function makeRoute(
   edge: DependencyEdge,
   prerequisite: GraphLayoutNode,
   dependent: GraphLayoutNode,
   options: GraphRouteOptions,
): GraphRoute {
   const {
      componentTop,
      componentBottom,
      exterior = false,
      waypoints = [],
   } = options;
   const start = {
      x: prerequisite.x + prerequisite.width,
      y: prerequisite.y + prerequisite.height / 2,
   };
   const end = {
      x: dependent.x,
      y: dependent.y + dependent.height / 2,
   };
   const startStub = { x: start.x + ROUTE_STUB_LENGTH, y: start.y };
   const endStub = { x: end.x - ROUTE_STUB_LENGTH, y: end.y };
   const segments: GraphCubicSegment[] = [];

   const addPoints = (points: GraphPoint[]) => {
      for (let index = 0; index + 1 < points.length; index++) {
         segments.push(cubicSegment(points[index], points[index + 1]));
      }
   };

   if (prerequisite.id === dependent.id) {
      const rail = componentTop - ROUTE_RAIL_OFFSET;
      addPoints([
         start,
         { x: start.x + 24, y: start.y },
         { x: start.x + 24, y: rail },
         { x: end.x - 24, y: rail },
         { x: end.x - 24, y: end.y },
         end,
      ]);
   } else if (dependent.rank - prerequisite.rank === 1) {
      segments.push(cubicSegment(start, end));
   } else if (prerequisite.rank < dependent.rank && !exterior) {
      const points: GraphPoint[] = [start, startStub];

      for (const waypoint of waypoints) {
         points.push(
            { x: waypoint.x - GRAPH_NODE_WIDTH / 2 - ROUTE_STUB_LENGTH, y: waypoint.y },
            { x: waypoint.x, y: waypoint.y },
            { x: waypoint.x + GRAPH_NODE_WIDTH / 2 + ROUTE_STUB_LENGTH, y: waypoint.y },
         );
      }

      points.push(endStub, end);
      addPoints(points);
   } else {
      const rail = componentBottom + ROUTE_RAIL_OFFSET;
      addPoints([
         start,
         startStub,
         { x: startStub.x, y: rail },
         { x: endStub.x, y: rail },
         endStub,
         end,
      ]);
   }

   return {
      edge,
      segments,
      path: routePath(segments),
      bounds: routeBounds(segments),
   };
}
