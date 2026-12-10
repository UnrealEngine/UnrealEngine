// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { sortFailingChips } from "./failureChips";

export type SessionCounts = { phasesFailedCount: number, phasesUnspecifiedCount: number };

const failuresOf = (session: SessionCounts): number => session.phasesFailedCount + session.phasesUnspecifiedCount;

const compareText = (a: string, b: string) => a.localeCompare(b, undefined, { sensitivity: 'base' });

// later days (YYYY-MM-DD) first, never viewed last
export const compareRecencyDesc = (a?: string, b?: string): number => (b ?? '').localeCompare(a ?? '');

export const maxRecency = (days: Iterable<string | undefined>): string | undefined => {
    let max: string | undefined;
    for (const day of days) {
        if (day && (!max || day > max)) {
            max = day;
        }
    }
    return max;
};

// teams with a category first; the most recent day lifts a category, then a team inside it, then by name
export function orderTeams<T extends { name: string, category?: string }>(teams: readonly T[], recencyOf: (team: T) => string | undefined): T[] {
    const categoryOf = (team: T) => team.category?.trim().toLowerCase() ?? '';
    const categoryRecency = new Map<string, string | undefined>();
    teams.forEach(team => {
        const category = categoryOf(team);
        if (category) {
            categoryRecency.set(category, maxRecency([categoryRecency.get(category), recencyOf(team)]));
        }
    });
    return [...teams].sort((a, b) => {
        const catA = categoryOf(a);
        const catB = categoryOf(b);
        if (!catA !== !catB) {
            return catA ? -1 : 1;
        }
        const byCategory = catA && catA !== catB
            ? compareRecencyDesc(categoryRecency.get(catA), categoryRecency.get(catB)) || compareText(catA, catB) || (catA < catB ? -1 : 1)
            : 0;
        return byCategory || compareRecencyDesc(recencyOf(a), recencyOf(b)) || compareText(a.name, b.name);
    });
}

export type TeamIssueCounts = { newCount: number, knownCount: number };
export type IssueLike = { id?: string, errorFingerprints: readonly string[] };
// unknown: the fingerprints no issue of the test lists. matched: the issues listing at least one of its fingerprints.
export type TestIssueMatch<T extends IssueLike = IssueLike> = { unknown: Set<string>, matched: T[] };

// One test against the issues linked to it, the rule of the test rows. An issue reaches a test through its phases,
// so an issue of another test says nothing about this one, even when it lists the same fingerprint.
export function matchTestIssues<T extends IssueLike>(fingerprints: Iterable<string>, issues: Iterable<T>): TestIssueMatch<T> {
    const all = new Set(fingerprints);
    const unknown = new Set(all);
    const matched: T[] = [];
    for (const issue of issues) {
        const hits = issue.errorFingerprints.filter(f => all.has(f));
        if (hits.length > 0) {
            hits.forEach(f => unknown.delete(f));
            matched.push(issue);
        }
    }
    return { unknown, matched };
}

// The team's counts from its tests: a fingerprint new on any test counts once, an issue counts once however many tests it matches.
export function poolIssueMatches(matches: Iterable<TestIssueMatch>): TeamIssueCounts {
    const unknown = new Set<string>();
    const ids = new Set<string>();
    const anonymous = new Set<IssueLike>();
    for (const match of matches) {
        match.unknown.forEach(f => unknown.add(f));
        match.matched.forEach(issue => issue.id === undefined ? anonymous.add(issue) : ids.add(issue.id));
    }
    return { newCount: unknown.size, knownCount: ids.size + anonymous.size };
}

export type PhaseCounts = SessionCounts & { phasesSucceededCount: number };

export function sumPhases(sessions: Iterable<PhaseCounts>): { succeeded: number, failed: number, catastrophic: number } {
    let succeeded = 0;
    let failed = 0;
    let catastrophic = 0;
    for (const session of sessions) {
        succeeded += session.phasesSucceededCount;
        failed += session.phasesFailedCount;
        catastrophic += session.phasesUnspecifiedCount;
    }
    return { succeeded, failed, catastrophic };
}

// two decimals, rounded up so a failure never reads 0.00, and under 100 while a phase passes; 0 without a phase
export function failurePercent(failures: number, total: number): number {
    if (total <= 0) {
        return 0;
    }
    const percent = Math.ceil(failures * 10000 / total) / 100;
    return failures < total ? Math.min(percent, 99.99) : percent;
}

export type PlatformCue = 'new' | 'known';
export type PlatformImpact = { platform: string, failed: number, catastrophic: number, cue?: PlatformCue };
// one latest result of a test on a platform, with the keys the failing chips of a test row sort by
export type PlatformEntry = { platform?: string, session: SessionCounts, cue?: PlatformCue, knownOnly: boolean, time?: number, outcomeRank: number };

type RankedPlatform = PlatformImpact & { knownOnly: boolean, time?: number, outcomeRank: number };

// platforms with failures, in the order of the failing chips of a test row: new failures first, newest results, worst outcome, label
export function rankPlatforms(entries: Iterable<PlatformEntry>): PlatformImpact[] {
    const ranked = new Map<string, RankedPlatform>();
    for (const { platform, session, cue, knownOnly, time, outcomeRank } of entries) {
        if (!platform || failuresOf(session) === 0) {
            continue;
        }
        const impact = ranked.get(platform);
        if (!impact) {
            const { phasesFailedCount: failed, phasesUnspecifiedCount: catastrophic } = session;
            ranked.set(platform, { platform, failed, catastrophic, cue, knownOnly, time, outcomeRank });
            continue;
        }
        impact.failed += session.phasesFailedCount;
        impact.catastrophic += session.phasesUnspecifiedCount;
        impact.cue = impact.cue === 'new' || cue === 'new' ? 'new' : impact.cue ?? cue;
        impact.knownOnly &&= knownOnly;
        impact.time = time === undefined ? impact.time : Math.max(impact.time ?? time, time);
        impact.outcomeRank = Math.max(impact.outcomeRank, outcomeRank);
    }
    const sorted = sortFailingChips([...ranked.values()], {
        knownOnly: p => p.knownOnly, time: p => p.time, outcomeRank: p => p.outcomeRank, label: p => p.platform
    });
    return sorted.map(({ platform, failed, catastrophic, cue }) => ({ platform, failed, catastrophic, cue }));
}

// Mean of the rated tests, capped at one star above the worst test that caps, so a broken test is not averaged away.
// A test with too few runs to be trusted still counts in the mean but does not cap.
export function teamHealthStars(tests: readonly { stars: number, caps: boolean }[]): number | undefined {
    const rated = tests.filter(t => t.stars > 0);
    if (rated.length === 0) {
        return undefined;
    }
    const mean = Math.round(rated.reduce((sum, t) => sum + t.stars, 0) / rated.length);
    const capping = rated.filter(t => t.caps);
    return capping.length ? Math.min(mean, Math.min(...capping.map(t => t.stars)) + 1) : mean;
}

// The tests dragging the team down: rated below the team, or at lowStars and under. Worst first.
export function outstandingTests<T extends { name: string, stars: number, failureRate?: number }>(
    tests: readonly T[], teamStars: number | undefined, lowStars: number): T[] {
    if (teamStars === undefined) {
        return [];
    }
    return tests.filter(t => t.stars > 0 && (t.stars < teamStars || t.stars <= lowStars))
        .sort((a, b) => a.stars - b.stars || (b.failureRate ?? -1) - (a.failureRate ?? -1) || compareText(a.name, b.name));
}

export type TrendSession = SessionCounts & { start: Date };
// histories: one per environment, newest first
export type TrendTest = { excluded: boolean, histories: ReadonlyArray<ReadonlyArray<TrendSession>> };
export type TrendDirection = 'better' | 'worse' | 'same';
export type TrendDelta = { current: number, reference: number, direction: TrendDirection };
// staleDays: age of the newest latest result, set only when it is more than a week old
export type TeamTrend = { previous?: TrendDelta, weekAgo?: TrendDelta, staleDays?: number };

const DAY_MS = 24 * 60 * 60 * 1000;
const WEEK_MS = 7 * DAY_MS;
const HALF_WEEK_MS = WEEK_MS / 2;

type TrendSums = { current: number, reference: number, pairs: number };

// "now" is every latest result, so it matches what the rows show; an environment without a reference run had no failure then
function addLatest(sums: TrendSums, latest: TrendSession, reference?: TrendSession) {
    sums.current += failuresOf(latest);
    if (reference) {
        sums.reference += failuresOf(reference);
        sums.pairs++;
    }
}

function toDelta({ current, reference, pairs }: TrendSums): TrendDelta | undefined {
    if (pairs === 0) {
        return undefined;
    }
    return { current, reference, direction: current < reference ? 'better' : current > reference ? 'worse' : 'same' };
}

// the run closest to seven days before the latest, once the history spans a week
function weekReference(history: ReadonlyArray<TrendSession>): TrendSession | undefined {
    const ageOf = (s: TrendSession) => history[0].start.getTime() - s.start.getTime();
    const older = history.slice(1);
    if (!older.some(s => ageOf(s) >= WEEK_MS)) {
        return undefined;
    }
    // a run of the last few days is not "a week ago", however close to seven days it is
    return older.filter(s => ageOf(s) >= HALF_WEEK_MS)
        .reduce((best, s) => Math.abs(ageOf(s) - WEEK_MS) < Math.abs(ageOf(best) - WEEK_MS) ? s : best);
}

// previous: against the run before the latest. weekAgo: against weekReference.
export function computeTrend(tests: readonly TrendTest[], now: number = Date.now()): TeamTrend {
    const previous: TrendSums = { current: 0, reference: 0, pairs: 0 };
    const weekAgo: TrendSums = { current: 0, reference: 0, pairs: 0 };
    let newest = 0;
    for (const test of tests) {
        if (test.excluded) {
            continue;
        }
        for (const history of test.histories) {
            if (history.length === 0) {
                continue;
            }
            const latest = history[0];
            addLatest(previous, latest, history[1]);
            addLatest(weekAgo, latest, weekReference(history));
            // a missing, epoch or invalid date never becomes the newest
            const time = latest.start.getTime();
            if (time > newest) {
                newest = time;
            }
        }
    }
    const age = now - newest;
    // unknown dates say nothing about staleness
    const staleDays = newest > 0 && age > WEEK_MS ? Math.floor(age / DAY_MS) : undefined;
    return { previous: toDelta(previous), weekAgo: toDelta(weekAgo), staleDays };
}
