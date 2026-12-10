// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type NarrowEntry = { key: string, values: Readonly<Record<string, string | undefined>> };

export type NarrowFilter = ReadonlyMap<string, ReadonlySet<string>>;

export type ForkValue = { value: string, filtered: boolean, matchCount: number };

export type BeforeForkValue = { metaKey: string, value: string };

export type MetaNarrowing = { forkingKey?: string, before: BeforeForkValue[], values: ForkValue[], matchingKeys: string[] };

const isChecked = (filter: NarrowFilter, metaKey: string, value: string): boolean => !!filter.get(metaKey)?.has(value);

export const distinguishingKeys = (orderedKeys: string[][], commonKeys: string[]): string[] => {
    const common = new Set(commonKeys);
    const seen = new Set<string>();
    const keys: string[] = [];
    orderedKeys.forEach(list => list.forEach(key => {
        if (!common.has(key) && !seen.has(key)) {
            seen.add(key);
            keys.push(key);
        }
    }));
    return keys;
};

const matchEntries = (entries: NarrowEntry[], filter: NarrowFilter): NarrowEntry[] => entries.filter(e => {
    for (const [metaKey, checked] of filter) {
        if (checked.size === 0) continue;
        const value = e.values[metaKey];
        if (value === undefined || !checked.has(value)) return false;
    }
    return true;
});

export const narrowMetas = (entries: NarrowEntry[], keys: string[], filter: NarrowFilter): MetaNarrowing => {
    const matching = matchEntries(entries, filter);

    // with no match, describe the level the last checked key was clicked at so the labels stay
    let shown = matching;
    const checkedKeys = keys.filter(k => (filter.get(k)?.size ?? 0) > 0);
    let relaxed: NarrowFilter = filter;
    while (shown.length === 0 && checkedKeys.length > 0) {
        const next = new Map(relaxed);
        next.delete(checkedKeys.pop()!);
        relaxed = next;
        shown = matchEntries(entries, relaxed);
    }

    const valuesOf = (key: string): Set<string> => {
        const set = new Set<string>();
        shown.forEach(e => { const v = e.values[key]; if (v !== undefined) set.add(v); });
        return set;
    };

    const withValues = keys.filter(key => valuesOf(key).size > 0);
    const forkingKey = keys.find(key => valuesOf(key).size > 1) ?? withValues[withValues.length - 1];
    const matchingKeys = matching.map(e => e.key);
    if (forkingKey === undefined) return { before: [], values: [], matchingKeys };

    const before = withValues
        .slice(0, withValues.indexOf(forkingKey))
        .map(metaKey => ({ metaKey, value: Array.from(valuesOf(metaKey))[0] }));
    const domainOf = (key: string): Set<string> => {
        const set = new Set<string>();
        entries.forEach(e => { const v = e.values[key]; if (v !== undefined) set.add(v); });
        return set;
    };
    const values = Array.from(domainOf(forkingKey)).sort((x, y) => x.localeCompare(y)).map(value => ({
        value,
        filtered: isChecked(filter, forkingKey, value),
        matchCount: matching.filter(e => e.values[forkingKey] === value).length
    }));
    return { forkingKey, before, values, matchingKeys };
};

// entry keys grouped under the fork values in that order, input order kept inside a group, entries without the key or with an unlisted value last
export const groupKeysByFork = (entries: NarrowEntry[], forkingKey: string | undefined, values: string[]): string[] => {
    if (forkingKey === undefined) return entries.map(e => e.key);
    const rank = new Map(values.map((v, i) => [v, i]));
    return entries
        .map((e, i) => ({ key: e.key, i, rank: rank.get(e.values[forkingKey] ?? '') ?? values.length }))
        .sort((a, b) => a.rank - b.rank || a.i - b.i)
        .map(x => x.key);
};

export const toggleNarrowValue =(filter: NarrowFilter, metaKey: string, value: string): NarrowFilter => {
    const next = new Map(Array.from(filter, ([k, v]) => [k, new Set(v)]));
    const set = next.get(metaKey) ?? new Set<string>();
    if (!set.delete(value)) set.add(value);
    if (set.size === 0) next.delete(metaKey);
    else next.set(metaKey, set);
    return next;
};

export const widenFrom = (filter: NarrowFilter, before: BeforeForkValue[], metaKey: string): NarrowFilter => {
    const start = before.findIndex(b => b.metaKey === metaKey);
    if (start < 0) return filter;
    return before.slice(start).reduce(
        (acc, b) => isChecked(acc, b.metaKey, b.value) ? toggleNarrowValue(acc, b.metaKey, b.value) : acc,
        filter
    );
};

export const pruneNarrowFilter = (filter: NarrowFilter, entries: NarrowEntry[]): NarrowFilter => {
    const next = new Map<string, ReadonlySet<string>>();
    filter.forEach((checked, metaKey) => {
        const kept = new Set(Array.from(checked).filter(value => entries.some(e => e.values[metaKey] === value)));
        if (kept.size > 0) next.set(metaKey, kept);
    });
    return next;
};

export const metaValueDomain = (entries: NarrowEntry[], keys: string[]): string[] => {
    const values = new Set<string>();
    entries.forEach(e => keys.forEach(key => {
        const value = e.values[key];
        if (value !== undefined) values.add(value);
    }));
    return Array.from(values).sort((a, b) => a.localeCompare(b));
};
