// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { GraphCubicSegment, GraphPoint, GraphRect } from "../../../src/components/jobDependencyGraph/layout/GraphLayoutTypes";

/** JSDOM has no text metrics. Edge rendering deliberately needs no canvas context. */
export function installGraphTextMock(): () => void {
   const original = HTMLCanvasElement.prototype.getContext;
   HTMLCanvasElement.prototype.getContext = function (type: string) {
      return type === "2d" ? { measureText: (text: string) => ({ width: text.length * 7 }) } : null;
   } as typeof original;
   return () => { HTMLCanvasElement.prototype.getContext = original; };
}

export function baseEdges(container: ParentNode): SVGPathElement[] {
   return [...container.querySelectorAll<SVGPathElement>("[data-dependency-edge-layer='base'] path")];
}

export function activeEdges(container: ParentNode): SVGPathElement[] {
   return [...container.querySelectorAll<SVGPathElement>("path[data-dependency-edge-active]")];
}

export function edgeColors(container: ParentNode): (string | null)[] {
   return activeEdges(container).map(path => path.getAttribute("stroke")).sort();
}

/** Flattens a cubic segment into line segments within `tolerance`, for geometric assertions on routes. */
export function flattenCubic(segment: GraphCubicSegment, tolerance = .75, depth = 0): GraphPoint[] {
   const flatness = Math.max(
      Math.abs(segment.p0.x - 2 * segment.p1.x + segment.p2.x),
      Math.abs(segment.p1.x - 2 * segment.p2.x + segment.p3.x),
      Math.abs(segment.p0.y - 2 * segment.p1.y + segment.p2.y),
      Math.abs(segment.p1.y - 2 * segment.p2.y + segment.p3.y),
   );
   if (flatness <= tolerance || depth >= 12) {
      return [{ ...segment.p0 }, { ...segment.p3 }];
   }

   const mid = (first: GraphPoint, second: GraphPoint) => ({ x: (first.x + second.x) / 2, y: (first.y + second.y) / 2 });
   const p01 = mid(segment.p0, segment.p1);
   const p12 = mid(segment.p1, segment.p2);
   const p23 = mid(segment.p2, segment.p3);
   const p012 = mid(p01, p12);
   const p123 = mid(p12, p23);
   const center = mid(p012, p123);
   const left = flattenCubic({ p0: segment.p0, p1: p01, p2: p012, p3: center }, tolerance, depth + 1);
   const right = flattenCubic({ p0: center, p1: p123, p2: p23, p3: segment.p3 }, tolerance, depth + 1);
   return [...left, ...right.slice(1)];
}

/** Liang–Barsky test of a line segment against a rectangle grown by `margin`. */
export function segmentIntersectsRect(start: GraphPoint, end: GraphPoint, rect: GraphRect, margin = 0): boolean {
   const left = rect.x - margin;
   const right = rect.x + rect.width + margin;
   const top = rect.y - margin;
   const bottom = rect.y + rect.height + margin;
   const inside = (point: GraphPoint) => point.x >= left && point.x <= right && point.y >= top && point.y <= bottom;
   if (inside(start) || inside(end)) {
      return true;
   }

   let minimum = 0;
   let maximum = 1;
   const dx = end.x - start.x;
   const dy = end.y - start.y;
   const clip = (direction: number, distance: number) => {
      if (direction === 0) {
         return distance >= 0;
      }
      const time = distance / direction;
      if (direction < 0) {
         if (time > maximum) {
            return false;
         }
         minimum = Math.max(minimum, time);
      } else {
         if (time < minimum) {
            return false;
         }
         maximum = Math.min(maximum, time);
      }
      return true;
   };
   return clip(-dx, start.x - left)
      && clip(dx, right - start.x)
      && clip(-dy, start.y - top)
      && clip(dy, bottom - start.y)
      && minimum <= maximum;
}
