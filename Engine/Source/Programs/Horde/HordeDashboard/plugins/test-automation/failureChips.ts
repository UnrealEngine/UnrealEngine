// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type FailureLink = { phaseKey?: string, knownOnly: boolean, target?: 'new' | 'known', newCount: number };

// server lists entries and phases in session phase order, so the first match is the earliest failure
export function firstFailurePhase(
    fingerprints: ReadonlyMap<string, readonly string[]> | undefined,
    unacknowledged: ReadonlySet<string>,
    failingPhaseCount: number): FailureLink {
    let firstNew: string | undefined;
    let first: string | undefined;
    let hasEntry = false;
    let hasNew = false;
    let newCount = 0;
    const phaseKeys = new Set<string>();
    for (const [fingerprint, phases] of fingerprints ?? []) {
        hasEntry = true;
        const isNew = unacknowledged.has(fingerprint);
        hasNew ||= isNew;
        if (isNew) newCount++;
        phases.forEach(phase => phaseKeys.add(phase));
        if (!phases.length) continue;
        first ??= phases[0];
        if (isNew) firstNew ??= phases[0];
    }
    const phaseKey = firstNew ?? first;
    const target = phaseKey === undefined ? undefined : firstNew === undefined ? 'known' : 'new';
    return { phaseKey, knownOnly: hasEntry && !hasNew && phaseKeys.size >= failingPhaseCount, target, newCount };
}

export function sortFailingChips<T>(items: readonly T[], keys: {
    knownOnly: (item: T) => boolean,
    time: (item: T) => number | undefined,
    outcomeRank: (item: T) => number,
    label: (item: T) => string
}): T[] {
    return [...items].sort((a, b) => {
        const known = Number(keys.knownOnly(a)) - Number(keys.knownOnly(b));
        if (known) return known;
        const ta = keys.time(a);
        const tb = keys.time(b);
        if (ta !== tb) {
            if (ta === undefined) return 1;
            if (tb === undefined) return -1;
            return tb - ta;
        }
        return keys.outcomeRank(b) - keys.outcomeRank(a) || keys.label(a).localeCompare(keys.label(b), undefined, { sensitivity: 'base' });
    });
}
