// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type PreflightPhaseInput = { key: string, name: string, outcome: string, failed: boolean, errorFingerprint?: string, phaseRefId?: string };
export type PreflightIssueInput = {
    key: string, id?: string, summary?: string, externalIssueKey?: string, errorFingerprints: readonly string[],
    matchPhase(phaseId: string): boolean
};
export type BasePhaseInput = { key: string, ran: boolean, failed: boolean, errorFingerprint?: string };
export type BaseState = 'introduced' | 'preexisting' | 'changed' | 'unverified' | 'missing' | 'noBase';

export type PreflightFailureGroup<I extends PreflightIssueInput = PreflightIssueInput> = {
    key: string,
    fingerprints: string[],
    phases: { key: string, name: string, outcome: string, baseState: BaseState, fingerprint?: string }[],
    issue?: I,
    baseState: BaseState
};

const phaseBaseState = (key: string, fingerprint?: string, basePhases?: readonly BasePhaseInput[]): BaseState => {
    if (!basePhases) return 'noBase';
    const base = basePhases.find(p => p.key === key);
    // only a phase that ran is evidence of a pass
    if (!base || !base.ran) return 'missing';
    if (!base.failed) return 'introduced';
    const baseFingerprint = base.errorFingerprint || undefined;
    // without a fingerprint on both sides the failures cannot be compared
    if (!baseFingerprint || !fingerprint) return 'unverified';
    return baseFingerprint === fingerprint ? 'preexisting' : 'changed';
};

// a group matches the base only when every phase does, so the worst state wins
const groupBaseState = (states: readonly BaseState[]): BaseState =>
    (['noBase', 'introduced', 'changed', 'unverified', 'missing'] as const).find(s => states.includes(s)) ?? 'preexisting';

// passed phases are skipped because their fingerprints are stale
export const groupPreflightFailures = <I extends PreflightIssueInput>(
    phases: readonly PreflightPhaseInput[], issues: readonly I[], basePhases?: readonly BasePhaseInput[]
): PreflightFailureGroup<I>[] => {
    const groups: PreflightFailureGroup<I>[] = [];
    const byGroupKey = new Map<string, PreflightFailureGroup<I>>();
    for (const phase of phases.filter(p => p.failed)) {
        // an empty string is no fingerprint
        const fingerprint = phase.errorFingerprint || undefined;
        const baseState = phaseBaseState(phase.key, fingerprint, basePhases);
        const entry = { key: phase.key, name: phase.name, outcome: phase.outcome, baseState, fingerprint };
        // same rule as the tracker: only an issue matching this phase covers it
        const covering = fingerprint && phase.phaseRefId !== undefined
            ? issues.filter(i => i.errorFingerprints.includes(fingerprint) && i.matchPhase(phase.phaseRefId!)) : [];
        // one row per issue like the tracker; uncovered phases group by fingerprint; prefixes keep the key kinds apart
        const targets = covering.length
            ? covering.map(issue => ({ key: `issue:${issue.key}`, issue }))
            : [{ key: fingerprint ? `fp:${fingerprint}` : `phase:${phase.key}`, issue: undefined }];
        for (const { key, issue } of targets) {
            let group = byGroupKey.get(key);
            if (!group) {
                group = { key, fingerprints: [], phases: [], issue, baseState: 'noBase' };
                groups.push(group);
                byGroupKey.set(key, group);
            }
            group.phases.push(entry);
            if (fingerprint && !group.fingerprints.includes(fingerprint)) group.fingerprints.push(fingerprint);
        }
    }
    groups.forEach(g => { g.baseState = groupBaseState(g.phases.map(p => p.baseState)); });
    // groups that differ from the base lead, then new before known; sort is stable
    const differs = (g: PreflightFailureGroup<I>) => ['introduced', 'changed', 'unverified', 'missing'].includes(g.baseState);
    const rank = (g: PreflightFailureGroup<I>) => (differs(g) ? 0 : 2) + (g.issue ? 1 : 0);
    return groups.sort((a, b) => rank(a) - rank(b));
};

export const summarizePreflightFailures = (groups: readonly PreflightFailureGroup[]): { knownIssueCount: number, newCount: number } => {
    const keys = new Set(groups.filter(g => g.issue).map(g => g.issue!.key));
    return { knownIssueCount: keys.size, newCount: groups.filter(g => !g.issue).length };
};

// the stream rarely has a run at the preflight's own commit, so fall back to the closest earlier one
export const nearestBaseRun = <T extends { commitOrder: number }>(
    history: readonly T[], commitOrder: number
): { run: T, exact: boolean } | undefined => {
    let run: T | undefined;
    for (const entry of history) {
        if (entry.commitOrder <= commitOrder && (!run || entry.commitOrder > run.commitOrder)) run = entry;
    }
    return run && { run, exact: run.commitOrder === commitOrder };
};

export type BaseMatchSummary ={ matching: number, total: number, allMatch: boolean };

// noBase groups were not compared, so they stay out of the total
export const baseMatchSummary = (groups: readonly PreflightFailureGroup[]): BaseMatchSummary => {
    const compared = groups.filter(g => g.baseState !== 'noBase');
    const matching = compared.filter(g => g.baseState === 'preexisting').length;
    return { matching, total: compared.length, allMatch: compared.length > 0 && matching === compared.length };
};
