// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { useLayoutEffect, useState } from "react";
import type { GraphViewport } from "../layout/GraphLayoutTypes";

/** Tracks an element's client size. Pass the returned callback as the element's ref. */
export function useElementSize<T extends HTMLElement>(): [(element: T | null) => void, GraphViewport] {
   const [element, setElement] = useState<T | null>(null);
   const [size, setSize] = useState<GraphViewport>({ width: 0, height: 0 });

   useLayoutEffect(() => {
      if (!element) {
         return;
      }
      const update = () => setSize(previous => {
         const width = element.clientWidth;
         const height = element.clientHeight;
         return previous.width === width && previous.height === height ? previous : { width, height };
      });
      update();
      const observer = new ResizeObserver(update);
      observer.observe(element);
      return () => observer.disconnect();
   }, [element]);

   return [setElement, size];
}
