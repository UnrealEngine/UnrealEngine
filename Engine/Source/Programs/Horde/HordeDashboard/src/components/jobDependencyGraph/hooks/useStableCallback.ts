// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { useCallback, useLayoutEffect, useRef } from "react";

export function useStableCallback<T extends (...args: any[]) => any>(callback: T): T {
   const callbackRef = useRef(callback);

   useLayoutEffect(() => {
      callbackRef.current = callback;
   });

   const stable = useCallback((...args: Parameters<T>) => callbackRef.current(...args), []);
   return stable as T;
}
