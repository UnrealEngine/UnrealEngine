// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// items without a key are dropped, groups keep the order of their first item
export function groupByKey<T>(items: Iterable<T>, keyOf: (item: T) => string | undefined): Map<string, T[]> {
    const groups = new Map<string, T[]>();
    for (const item of items) {
        const key = keyOf(item);
        if (!key) {
            continue;
        }
        const group = groups.get(key);
        if (group) {
            group.push(item);
        } else {
            groups.set(key, [item]);
        }
    }
    return groups;
}

// stable: the order inside each group is kept
export function demotedLast<T>(items: readonly T[], isDemoted: (item: T) => boolean): T[] {
    return [...items.filter(i => !isDemoted(i)), ...items.filter(isDemoted)];
}

// undefined rather than an empty map, the form the metadata filters expect for "no filter"
export function withoutKey<K, V>(map: ReadonlyMap<K, V> | undefined, key: K): Map<K, V> | undefined {
    if (!map) {
        return undefined;
    }
    const copy = new Map(map);
    copy.delete(key);
    return copy.size > 0 ? copy : undefined;
}
