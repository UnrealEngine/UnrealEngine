// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// SVG text can't ellipsize, so node names are measured and truncated in script.

export const GRAPH_FONT_FAMILY = "Horde Open Sans Regular";
export const GRAPH_NAME_WEIGHT = 600;
export const GRAPH_NAME_SIZE = 13;

const MAX_CACHE_ENTRIES = 4096;
const truncations = new Map<string, string>();
let context: CanvasRenderingContext2D | null | undefined;

/** Width in CSS pixels of `value` in the node-name font. */
export function measureGraphText(value: string): number {
   if (context === undefined) {
      context = document.createElement("canvas").getContext("2d");
      if (context) {
         context.font = `${GRAPH_NAME_WEIGHT} ${GRAPH_NAME_SIZE}px "${GRAPH_FONT_FAMILY}", Arial, sans-serif`;
      }
   }
   return context ? context.measureText(value).width : value.length * GRAPH_NAME_SIZE * .56;
}

/**
 * Truncates `value` with an ellipsis so it fits `width` CSS pixels in the node-name font. Pass a new `fontVersion`
 * once web fonts have loaded: earlier results were measured with a fallback font.
 */
export function truncateGraphText(value: string, width: number, fontVersion = 0): string {
   const key = `${fontVersion}\u0000${width}\u0000${value}`;
   const cached = truncations.get(key);
   if (cached !== undefined) {
      return cached;
   }

   let result = value;
   if (measureGraphText(value) > width) {
      let low = 0;
      let high = value.length;
      while (low < high) {
         const middle = Math.ceil((low + high) / 2);
         if (measureGraphText(`${value.slice(0, middle)}…`) <= width) {
            low = middle;
         } else {
            high = middle - 1;
         }
      }
      result = `${value.slice(0, Math.max(1, low))}…`;
   }

   if (truncations.size >= MAX_CACHE_ENTRIES) {
      truncations.delete(truncations.keys().next().value!);
   }
   truncations.set(key, result);
   return result;
}
