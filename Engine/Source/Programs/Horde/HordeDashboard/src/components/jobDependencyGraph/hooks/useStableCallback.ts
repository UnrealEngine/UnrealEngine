// Copyright Epic Games, Inc. All Rights Reserved.

import { useCallback, useLayoutEffect, useRef } from "react";

export function useStableCallback<T extends (...args: any[]) => any>(callback: T): T {
   const callbackRef = useRef(callback);

   useLayoutEffect(() => {
      callbackRef.current = callback;
   });

   const stable = useCallback((...args: Parameters<T>) => callbackRef.current(...args), []);
   return stable as T;
}
