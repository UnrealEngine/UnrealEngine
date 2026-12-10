// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { useWindowSize } from "horde/base/utilities/hooks";
import { StoreKey, userStorage } from "./testAutomationUserStorage";

export const clampDetailsHeight = (value: number, min: number, max: number) => Math.min(max, Math.max(min, value));

export const initialDetailsHeight = (saved: number | undefined, windowHeight: number, ratio: number, min: number) =>
    Math.max(min, saved ?? Math.round(windowHeight * ratio));

type DetailsSplitOptions = { storageKey: string, minDetailsHeight: number, minListHeight: number, defaultRatio: number };

// ported from TestIssuesSplitPanel; the tracker keeps its own copy until it adopts this hook
export const useDetailsSplit = ({ storageKey, minDetailsHeight, minListHeight, defaultRatio }: DetailsSplitOptions) => {
    // the key helper returns a new object per call, which would rerun the unmount cleanup on every render
    const heightStorageKey = useMemo(() => StoreKey.IssueDetailsHeight(storageKey), [storageKey]);
    const { height: windowHeight } = useWindowSize();
    const [detailsHeight, setDetailsHeight] = useState<number>(
        () => initialDetailsHeight(userStorage.getItem(heightStorageKey), windowHeight, defaultRatio, minDetailsHeight));
    const detailsHeightRef = useRef(detailsHeight);
    const stopDragRef = useRef<(() => void) | null>(null);
    const containerRef = useRef<HTMLDivElement>(null);
    const [availableHeight, setAvailableHeight] = useState<number>(windowHeight);
    // the list keeps its minimum first; details only gets what is left over
    const maxDetailsHeight = Math.max(0, availableHeight - minListHeight);
    const maxDetailsHeightRef = useRef(maxDetailsHeight);

    useEffect(() => { detailsHeightRef.current = detailsHeight; }, [detailsHeight]);
    useEffect(() => { maxDetailsHeightRef.current = maxDetailsHeight; }, [maxDetailsHeight]);

    // measure the real available height instead of assuming the full window
    useEffect(() => {
        const container = containerRef.current;
        if (!container) return;
        const observer = new ResizeObserver(entries => {
            const height = entries[0]?.contentRect.height;
            if (height) setAvailableHeight(height);
        });
        observer.observe(container);
        return () => observer.disconnect();
    }, []);

    useEffect(() => {
        setDetailsHeight(current => clampDetailsHeight(current, minDetailsHeight, maxDetailsHeight));
    }, [maxDetailsHeight, minDetailsHeight]);

    useEffect(() => () => {
        // pointerup never reaches a divider that unmounted mid-drag
        stopDragRef.current?.();
        userStorage.setItem(heightStorageKey, detailsHeightRef.current);
    }, [heightStorageKey]);

    // pointer capture keeps tracking the drag off-element
    const onResizerPointerDown = useCallback((downEvent: React.PointerEvent<HTMLDivElement>) => {
        if (downEvent.button !== 0) return;
        downEvent.preventDefault();
        const target = downEvent.currentTarget;
        target.setPointerCapture(downEvent.pointerId);
        const detailsElement = target.nextElementSibling as HTMLElement | null;

        const startY = downEvent.clientY;
        const startHeight = detailsHeightRef.current;
        let latestHeight = startHeight;
        const previousUserSelect = document.body.style.userSelect;
        document.body.style.userSelect = 'none';

        const onPointerMove = (moveEvent: PointerEvent) => {
            latestHeight = clampDetailsHeight(startHeight + (startY - moveEvent.clientY), minDetailsHeight, maxDetailsHeightRef.current);
            // mutate the DOM during the drag so children do not re-render on every pointermove
            if (detailsElement) detailsElement.style.height = `${latestHeight}px`;
        };
        const stopDrag = () => {
            document.body.style.userSelect = previousUserSelect;
            target.removeEventListener('pointermove', onPointerMove);
            target.removeEventListener('pointerup', stopDrag);
            target.removeEventListener('pointercancel', stopDrag);
            stopDragRef.current = null;
            setDetailsHeight(latestHeight);
        };
        stopDragRef.current = stopDrag;
        target.addEventListener('pointermove', onPointerMove);
        target.addEventListener('pointerup', stopDrag);
        target.addEventListener('pointercancel', stopDrag);
    }, [minDetailsHeight]);

    return { containerRef, detailsHeight, maxDetailsHeight, onResizerPointerDown };
};
