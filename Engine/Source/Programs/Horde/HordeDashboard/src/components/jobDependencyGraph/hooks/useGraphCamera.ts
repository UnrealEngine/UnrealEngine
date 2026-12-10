// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import React, { useCallback, useEffect, useLayoutEffect, useMemo, useRef, useState } from "react";
import { GRAPH_MAX_ZOOM, GraphCamera, GraphPoint, GraphRect, GraphViewport } from "../layout/GraphLayoutTypes";
import { fitGraph } from "../layout/GraphViewport";

/**
 * Node names show at or above this scale and hide at or below NAME_HIDE_SCALE. In between they keep their state,
 * so zooming through the threshold doesn't flicker.
 */
export const NAME_SHOW_SCALE = .30;
export const NAME_HIDE_SCALE = .26;
const MIN_ZOOM = .15;
const DRAG_THRESHOLD_PX = 4;
const REVEAL_MARGIN_PX = 16;

export function namesVisibleForScale(previous: boolean, scale: number): boolean {
   if (scale >= NAME_SHOW_SCALE) {
      return true;
   }
   if (scale <= NAME_HIDE_SCALE) {
      return false;
   }
   return previous;
}

/** Zooms around a viewport point. Zooming out never raises a scale that is already below the minimum. */
export function zoomCamera(camera: GraphCamera, factor: number, point: GraphPoint, minimum: number): GraphCamera {
   const floor = factor < 1 ? Math.min(minimum, camera.k) : minimum;
   const k = Math.max(floor, Math.min(GRAPH_MAX_ZOOM, camera.k * factor));
   if (k === camera.k) {
      return camera;
   }
   return { x: point.x - (point.x - camera.x) * k / camera.k, y: point.y - (point.y - camera.y) * k / camera.k, k };
}

export function centerCamera(rect: GraphRect, viewport: GraphViewport, k: number): GraphCamera {
   return { x: viewport.width / 2 - (rect.x + rect.width / 2) * k, y: viewport.height / 2 - (rect.y + rect.height / 2) * k, k };
}

export type GraphCameraControls = {
   camera: GraphCamera;
   namesVisible: boolean;
   fit: () => void;
   /** Centers a node at a scale where its name is readable. */
   centerOn: (rect: GraphRect) => void;
   /** Like centerOn, but does nothing if the node is already on screen at a scale of at least `minimumScale`. */
   reveal: (rect: GraphRect, minimumScale?: number) => void;
   zoomBy: (factor: number) => void;
   panBy: (dx: number, dy: number) => void;
   /** Callback ref for the SVG that receives wheel and drag input. */
   setSurface: (element: SVGSVGElement | null) => void;
   pointerHandlers: Pick<React.DOMAttributes<SVGSVGElement>, "onPointerDown" | "onPointerMove" | "onPointerUp" | "onPointerCancel">;
   /** True for the click that ends a drag, which shouldn't select anything. */
   isDragClick: () => boolean;
};

type CameraState = { camera: GraphCamera; namesVisible: boolean };
type Drag = { pointerId: number; x: number; y: number; moved: boolean; startedOnNode: boolean };

export function useGraphCamera(viewport: GraphViewport, bounds: GraphRect | undefined, onBackgroundClick: () => void): GraphCameraControls {
   const [state, setState] = useState<CameraState>({ camera: { x: 0, y: 0, k: 1 }, namesVisible: true });
   const [surface, setSurface] = useState<SVGSVGElement | null>(null);
   const minimum = bounds ? Math.min(MIN_ZOOM, fitGraph(bounds, viewport).k) : MIN_ZOOM;
   const minimumRef = useRef(minimum);
   useLayoutEffect(() => { minimumRef.current = minimum; }, [minimum]);

   const update = useCallback((next: (camera: GraphCamera) => GraphCamera) => setState(previous => {
      const camera = next(previous.camera);
      return camera === previous.camera ? previous : { camera, namesVisible: namesVisibleForScale(previous.namesVisible, camera.k) };
   }), []);

   // Wheel input arrives faster than frames; apply every sample of a frame at once, each around its own pointer position.
   useEffect(() => {
      if (!surface) {
         return;
      }
      let frame: number | undefined;
      let samples: Array<GraphPoint & { delta: number }> = [];
      const onWheel = (event: WheelEvent) => {
         event.preventDefault();
         const delta = -event.deltaY * (event.deltaMode === 1 ? .05 : event.deltaMode ? 1 : .002) * (event.ctrlKey ? 10 : 1);
         if (!delta) {
            return;
         }
         const rect = surface.getBoundingClientRect();
         samples.push({ x: event.clientX - rect.left, y: event.clientY - rect.top, delta });
         frame ??= requestAnimationFrame(() => {
            frame = undefined;
            const pending = samples;
            samples = [];
            update(camera => pending.reduce(
               (current, sample) => zoomCamera(current, 2 ** sample.delta, sample, minimumRef.current),
               camera));
         });
      };
      surface.addEventListener("wheel", onWheel, { passive: false });
      return () => {
         surface.removeEventListener("wheel", onWheel);
         if (frame !== undefined) {
            cancelAnimationFrame(frame);
         }
      };
   }, [surface, update]);

   const dragRef = useRef<Drag>();
   const dragClickRef = useRef(false);
   const panRef = useRef<{ dx: number; dy: number; frame?: number }>({ dx: 0, dy: 0 });
   useEffect(() => () => {
      if (panRef.current.frame !== undefined) {
         cancelAnimationFrame(panRef.current.frame);
      }
   }, []);

   const panBy = useCallback((dx: number, dy: number) => update(camera => ({ ...camera, x: camera.x + dx, y: camera.y + dy })), [update]);

   const pointerHandlers = useMemo<GraphCameraControls["pointerHandlers"]>(() => ({
      onPointerDown: event => {
         if (event.button !== 0) {
            return;
         }
         dragRef.current = {
            pointerId: event.pointerId,
            x: event.clientX,
            y: event.clientY,
            moved: false,
            startedOnNode: !!(event.target as Element).closest("[data-dependency-node]"),
         };
      },
      onPointerMove: event => {
         const drag = dragRef.current;
         if (!drag || drag.pointerId !== event.pointerId) {
            return;
         }
         const dx = event.clientX - drag.x;
         const dy = event.clientY - drag.y;
         if (!drag.moved) {
            if (Math.hypot(dx, dy) < DRAG_THRESHOLD_PX) {
               return;
            }
            drag.moved = true;
            event.currentTarget.setPointerCapture(event.pointerId);
         }
         drag.x = event.clientX;
         drag.y = event.clientY;
         const pan = panRef.current;
         pan.dx += dx;
         pan.dy += dy;
         pan.frame ??= requestAnimationFrame(() => {
            const { dx: panX, dy: panY } = pan;
            pan.dx = pan.dy = 0;
            pan.frame = undefined;
            panBy(panX, panY);
         });
      },
      onPointerUp: event => {
         const drag = dragRef.current;
         if (!drag || drag.pointerId !== event.pointerId) {
            return;
         }
         dragRef.current = undefined;
         if (drag.moved) {
            dragClickRef.current = true;
            requestAnimationFrame(() => { dragClickRef.current = false; });
         } else if (!drag.startedOnNode) {
            onBackgroundClick();
         }
      },
      onPointerCancel: () => { dragRef.current = undefined; },
   }), [onBackgroundClick, panBy]);

   const fit = useCallback(() => {
      if (bounds) {
         update(() => fitGraph(bounds, viewport));
      }
   }, [bounds, update, viewport]);

   const centerOn = useCallback((rect: GraphRect) => update(camera =>
      centerCamera(rect, viewport, Math.min(GRAPH_MAX_ZOOM, Math.max(NAME_SHOW_SCALE, camera.k)))), [update, viewport]);

   const reveal = useCallback((rect: GraphRect, minimumScale = NAME_SHOW_SCALE) => update(camera => {
      const left = camera.x + rect.x * camera.k;
      const top = camera.y + rect.y * camera.k;
      const visible = left >= REVEAL_MARGIN_PX && top >= REVEAL_MARGIN_PX
         && left + rect.width * camera.k <= viewport.width - REVEAL_MARGIN_PX
         && top + rect.height * camera.k <= viewport.height - REVEAL_MARGIN_PX;
      return visible && camera.k >= minimumScale ? camera : centerCamera(rect, viewport, Math.max(minimumScale, camera.k));
   }), [update, viewport]);

   const zoomBy = useCallback((factor: number) => {
      const center = { x: viewport.width / 2, y: viewport.height / 2 };
      update(camera => zoomCamera(camera, factor, center, minimumRef.current));
   }, [update, viewport]);

   const isDragClick = useCallback(() => dragClickRef.current, []);

   return {
      camera: state.camera,
      namesVisible: state.namesVisible,
      fit,
      centerOn,
      reveal,
      zoomBy,
      panBy,
      setSurface,
      pointerHandlers,
      isDragClick,
   };
}
