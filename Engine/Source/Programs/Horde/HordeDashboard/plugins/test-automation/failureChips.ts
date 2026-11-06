// Copyright Epic Games, Inc. All Rights Reserved.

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

export function sortKnownOnlyLast<T>(items: readonly T[], knownOnly: (item: T) => boolean): T[] {
    return [...items].sort((a, b) => Number(knownOnly(a)) - Number(knownOnly(b)));
}
