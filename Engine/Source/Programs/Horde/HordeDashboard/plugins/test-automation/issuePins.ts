// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type PinSyncPlan = { added: string[], dropped: string[], listChanged: boolean };

// pins mirror the selection; the list only needs a refilter when a filtered-out issue enters or leaves
export function planPinSync(pinned: ReadonlySet<string>, selectedKeys: Iterable<string>, isHidden: (key: string) => boolean): PinSyncPlan {
    const selected = new Set<string>(selectedKeys);
    const added: string[] = [];
    for (const key of selected) if (!pinned.has(key)) added.push(key);
    const dropped: string[] = [];
    for (const key of pinned) if (!selected.has(key)) dropped.push(key);
    const listChanged = added.some(isHidden) || dropped.some(isHidden);
    return { added, dropped, listChanged };
}

// pending entries that left the known set will never render, so they must not block the selection
export function settlePending<T extends { key: string }>(
    pending: T[], renderedKeys: ReadonlySet<string>, knownKeys: ReadonlySet<string>
): { waiting: T[], ready: boolean } {
    const waiting = pending.filter(p => knownKeys.has(p.key));
    return { waiting, ready: waiting.length > 0 && waiting.every(p => renderedKeys.has(p.key)) };
}
