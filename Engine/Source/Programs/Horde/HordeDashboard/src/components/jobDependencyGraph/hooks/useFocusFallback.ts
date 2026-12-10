// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { RefObject, useEffect, useLayoutEffect, useRef } from "react";

/**
 * When the focused element inside `container` is removed (for example a node that disappears after a poll),
 * focus `fallback` instead of letting focus drop to the page body. Checked after every render of the caller.
 */
export function useFocusFallback(container: RefObject<HTMLElement>, fallback: RefObject<HTMLElement>): void {
   const lastFocusedRef = useRef<Element | null>(null);

   useEffect(() => {
      const element = container.current;
      if (!element) {
         return;
      }
      const onFocusIn = (event: FocusEvent) => { lastFocusedRef.current = event.target as Element; };
      element.addEventListener("focusin", onFocusIn);
      return () => element.removeEventListener("focusin", onFocusIn);
   }, [container]);

   useLayoutEffect(() => {
      const lastFocused = lastFocusedRef.current;
      if (lastFocused && !lastFocused.isConnected && (!document.activeElement || document.activeElement === document.body)) {
         lastFocusedRef.current = null;
         fallback.current?.focus({ preventScroll: true });
      }
   });
}
