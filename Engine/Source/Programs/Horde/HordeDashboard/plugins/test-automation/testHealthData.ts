// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { action, makeObservable, observable } from "mobx";
import { MetadataRef, TestAudit, TestDataHandler, TestNameRef, TestRecipeRef, TestSessionResult } from "./testData";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { getUsersInfo } from "./api";
import { GetUserResponse } from "horde/backend/Api";
import { testIssueHandler, TestIssueType } from "./testIssue";
import { testTeamHandler } from "./testTeam";
import { displayOwners, ownersInherited } from "./testOwners";

export enum TestHealth {
    Healthy = "Healthy",
    Fair = "Fair",
    Unstable = "Unstable",
    Bad = "Bad",
    Broken = "Broken",
    NA = "N/A",
}

export const healthStars: Map<TestHealth, number> = new Map([
    [TestHealth.Healthy, 5],
    [TestHealth.Fair, 4],
    [TestHealth.Unstable, 3],
    [TestHealth.Bad, 2],
    [TestHealth.Broken, 1],
    [TestHealth.NA, 0],
]);

// Array.from rather than iterator helpers: ratedHealths runs when the module loads, before anything can render
const healthStarEntries = Array.from(healthStars.entries());

// the grade worth that many stars
export const healthFromStars = (stars: number): TestHealth | undefined => healthStarEntries.find(([, value]) => value === stars)?.[0];

// rated grades, best first
export const ratedHealths: TestHealth[] = healthStarEntries.filter(([, stars]) => stars > 0)
    .sort((a, b) => b[1] - a[1]).map(([health]) => health);

export const healthColors: Map<TestHealth, string> = new Map([
    [TestHealth.Healthy, "#67bc54"],
    [TestHealth.Fair, "#cae120ff"],
    [TestHealth.Unstable, "#c89320"],
    [TestHealth.Bad, "#ce7253ff"],
    [TestHealth.Broken, "#ce5353"],
    [TestHealth.NA, "#b5b5b5"],
]);

export enum TestCadence {
    Nightly = "Nightly",
    Incremental = "Incrementally",
    Hourly = "Hourly",
    Daily = "Daily",
    Limited = "Limited",
    Weekly = "Weekly",
    NotRun = "Not Run",
    NA = "N/A"
}

export const cadenceOrders: Map<TestCadence, number> = new Map([
    [TestCadence.Incremental, 0],
    [TestCadence.Hourly, 1],
    [TestCadence.Daily, 2],
    [TestCadence.Weekly, 3],
    [TestCadence.Limited, 4],
    [TestCadence.NotRun, 5],
    [TestCadence.NA, 6],
]);

export const cadenceColors: Map<TestCadence, string> = new Map([
    [TestCadence.Incremental, "#c8b72081"],
    [TestCadence.Hourly, "#9fce538d"],
    [TestCadence.Daily, "#53cea18d"],
    [TestCadence.Weekly, "#1f49a579"],
    [TestCadence.Limited, "#4a3e6c8b"],
    [TestCadence.NotRun, "#b5b5b516"],
    [TestCadence.NA, "#6e6e6e16"],
]);

export const booleanColors: Map<boolean, string> = new Map([
    [true, "#cbc82248"],
    [false, "#67676748"],
]);

export const minCadenceSampleCount = 3;

export function computeCadence(dedupedHistory: TestSessionResult[]): TestCadence {
    const runCount = dedupedHistory.length;
    if (runCount === 0) return TestCadence.NotRun;
    if (runCount < minCadenceSampleCount) return TestCadence.Limited;

    // history (and the dedupe pass over it) is ordered descending — oldest entry is last
    const oldestRunTime = dedupedHistory[dedupedHistory.length - 1].start.getTime();
    const rangeDayCount = (Date.now() - oldestRunTime) / (1000 * 60 * 60 * 24);
    const cadenceRate = rangeDayCount > 0 ? runCount / rangeDayCount : Infinity;

    if (cadenceRate > 24) return TestCadence.Incremental;      // more than 24 runs / 1 day
    if (cadenceRate > 3) return TestCadence.Hourly;            // more than 3 runs / 1 day
    if (cadenceRate > 0.4) return TestCadence.Daily;           // more than 3 runs / 7 days
    if (cadenceRate > 0.14) return TestCadence.Weekly;         // more than 1 run / 7 days
    return TestCadence.Limited;
}

class LazyString {
    constructor(getter: () => string | undefined) {
        this.getter = getter;
        this.cached = null;
    }

    get value() {
        if (this.cached === null) {
            this.cached = this.getter();
            this.getter = () => undefined;
        }
        return this.cached;
    }

    private getter: () => string | undefined;
    private cached: string | undefined | null;
}

export type TestHealthExplain = {
    catastrophicFailureRate: number;
    failureRate: number;
    successRate: number;
    redundantErrorRate: number;
}

export type TestHealthCounts = {
    phaseCount: number;
    failureCount: number;
    undefinedCount: number;
    successCount: number;
    fingerprintCount: number;
}

export type TestMetaHealth = {
    meta: MetadataRef;
    health: TestHealth;
    explain: TestHealthExplain;
    weight: number;
}

// Metadata with fewer phases than this can't cap the overall health
export const minHealthWeight = 3;

const percRound = (value: number) => Math.round(value * 100);

export function computeHealth(counts: TestHealthCounts): { health: TestHealth, stars: number, explain: TestHealthExplain } | undefined {
    if (counts.phaseCount <= 0) return undefined;
    const catastrophicFailureRate = counts.failureCount === 0 ? 0 : percRound(counts.undefinedCount / counts.failureCount);
    const failureRate = percRound(counts.failureCount / counts.phaseCount);
    const successRate = percRound(counts.successCount / counts.phaseCount);
    const redundantErrorRate = counts.failureCount === 0 ? 0 : percRound(1 - counts.fingerprintCount / counts.failureCount);
    let nStars = healthStars.get(TestHealth.Fair)!;
    if (failureRate > 15) {
        if (catastrophicFailureRate > 40 || successRate === 0) {
            nStars -= 2;
        } else {
            nStars -= 1;
        }
        if (redundantErrorRate < 80) {
            nStars += redundantErrorRate < 60 ? 1 : 0;
        } else if (failureRate > 40) {
            nStars -= 1;
        }
    }
    if (successRate > 60) {
        nStars += 1;
    }
    const health = healthFromStars(nStars) ?? TestHealth.NA;
    return { health, stars: healthStars.get(health)!, explain: { catastrophicFailureRate, failureRate, successRate, redundantErrorRate } };
}

// Weighted average of per-metadata stars, capped to one star above the worst well-sampled metadata
export function aggregateMetaHealth(metaHealths: TestMetaHealth[]): TestHealth | undefined {
    const rated = metaHealths.filter(m => healthStars.get(m.health)! > 0);
    const totalWeight = rated.reduce((acc, m) => acc + m.weight, 0);
    if (!totalWeight) return undefined;
    let nStars = Math.round(rated.reduce((acc, m) => acc + healthStars.get(m.health)! * m.weight, 0) / totalWeight);
    const sampled = rated.filter(m => m.weight >= minHealthWeight);
    if (sampled.length) {
        nStars = Math.min(nStars, Math.min(...sampled.map(m => healthStars.get(m.health)!)) + 1);
    }
    return healthFromStars(nStars);
}

export type TestHealthTiming = {
    medianToInterruptSecs: number;
    medianToCompleteRunSecs: number;
    latestCompletedRun: Date | undefined;
}

export class TestHealthItem {
    constructor(test: TestNameRef, handler: TestDataHandler, stream: string) {
        this.nameRef = test;
        this.handler = handler;
        this.metaRefs = [];
        this.health = TestHealth.NA;
        this.cadence = TestCadence.NA
        this.stream = stream;
        this.lazyDisplayMeta = new LazyString(() => undefined);
        makeObservable(this)
    }

    private handler: TestDataHandler;
    private lazyDisplayMeta: LazyString;
    private transientCopy?: TestAudit;

    nameRef: TestNameRef;
    metaRefs: MetadataRef[];
    health: TestHealth;
    cadence: TestCadence;
    stream: string;

    healthExplain?: TestHealthExplain;
    metaHealths: TestMetaHealth[] = [];
    timings?: TestHealthTiming;

    // Error fingerprints from the latest filtered sessions.
    errorFingerprints: Set<string> = new Set();

    // Unacknowledged fingerprints from the latest filtered sessions that are not covered by any known issue.
    unacknowledgedIssues: string[] = [];

    // Known test issues registered for this test; fetched post-aggregation once filtering settles.
    knownIssues: TestIssueType[] = [];

    updateIssues() {
        if (this.errorFingerprints.size) {
            const { knownIssues, unacknowledged: unacknowledgedFingerprints } = testIssueHandler.matchLatestFingerprints(this.nameRef.id, this.errorFingerprints);

            if (this.knownIssues.length !== knownIssues.length || unacknowledgedFingerprints.length !== this.unacknowledgedIssues.length) {
                this.setUpdated();
            }
            this.knownIssues = knownIssues;
            this.unacknowledgedIssues = unacknowledgedFingerprints;
        } else if (!!this.knownIssues.length || !!this.unacknowledgedIssues.length) {
            this.knownIssues = [];
            this.unacknowledgedIssues = [];
            this.setUpdated();
        }
    }

    @observable
    updated: number = 0;
    @action
    setUpdated() {
        this.updated += 1;
    }
    subscribeUpdate() {
        if (this.updated) { }
    }

    get displayMeta() {
        return this.lazyDisplayMeta.value;
    }
    setLazyDisplayMeta(getter: () => string | undefined) {
        this.lazyDisplayMeta = new LazyString(getter);
    }

    private getOrStartTransaction(): TestAudit {
        if (!this.transientCopy) {
            this.transientCopy = this.handler.startAuditFrom(this.nameRef);
        }
        return this.transientCopy;
    }

    private get audit(): TestAudit | undefined {
        return this.transientCopy ?? this.handler.testAudits.get(this.nameRef)?.getLatest();
    }

    get isTransient(): boolean {
        return this.transientCopy !== undefined;
    }

    async commitTransaction() {
        if (!this.isTransient) return;

        const copy = this.transientCopy!;
        const differs = (a?: string, b?: string) => (a ?? "").toLowerCase() !== (b ?? "").toLowerCase();
        // unset audit fields fall back to the name ref
        const team = copy.team ?? this.nameRef.team;
        const teamChanged = differs(team, this.nameRef.team);
        const metaChanged = teamChanged || differs(copy.harness ?? this.nameRef.harness, this.nameRef.harness) || differs(copy.profile ?? this.nameRef.profile, this.nameRef.profile);

        // keep the edits on failure so the user can retry
        if (!await this.handler.testAudits.get(this.nameRef)?.post(this.transientCopy!)) {
            return;
        }

        this.transientCopy = undefined;
        // mirror the server until the refetch, like postAudits
        if (copy.team !== undefined) this.nameRef.team = copy.team;
        if (copy.harness !== undefined) this.nameRef.harness = copy.harness;
        if (copy.profile !== undefined) this.nameRef.profile = copy.profile;
        if (metaChanged) {
            await this.handler.refetchCurrentStreamTests();
        }
        if (teamChanged) {
            this.handler.ensureTeamInFilter(team);
        }
        this.setUpdated();
    }

    discardTransaction() {
        if (this.isTransient) {
            this.transientCopy = undefined;
            this.setUpdated();
        }
    }

    stashTransaction() {
        if (this.isTransient) {
            userStorage.setItem(StoreKey.HealthDetailsTransaction, this.transientCopy);
        }
    }

    loadStashedTransaction() {
        const stash = userStorage.getItem(StoreKey.HealthDetailsTransaction) as TestAudit | undefined;
        if (stash && stash.testId === this.nameRef.id) {
            this.transientCopy = stash;
            userStorage.setItem(StoreKey.HealthDetailsTransaction, undefined);
            return true;
        }
        return false;
    }

    get name() {
        return this.nameRef.name;
    }

    get profile() {
        return this.audit?.profile ?? this.nameRef.profile;
    }
    
    set profile(value: string | undefined) {
        this.getOrStartTransaction().profile = value;
        this.setUpdated();
    }

    get team() {
        return this.audit?.team ?? this.nameRef.team;
    }

    set team(value: string | undefined) {
        this.getOrStartTransaction().team = value;
        this.setUpdated();
    }

    get harness() {
        return this.audit?.harness ?? this.nameRef.harness;
    }

    set harness(value: string | undefined) {
        this.getOrStartTransaction().harness = value;
        this.setUpdated();
    }

    get intent() {
        return this.audit?.intent ?? this.nameRef.intent;
    }

    set intent(value: string | undefined) {
        this.getOrStartTransaction().intent = value;
        this.setUpdated();
    }

    get underAudit() {
        return !!this.audit?.isUnderAudit;
    }

    set underAudit(value: boolean) {
        this.getOrStartTransaction().isUnderAudit = value;
        if (value) {
            this.getOrStartTransaction().lastAuditDate = new Date(Date.now());
        }
        this.setUpdated();
    }

    get lastAuditDate() {
        return this.audit?.lastAuditDate;
    }

    set lastAuditDate(value: Date | undefined) {
        this.getOrStartTransaction().lastAuditDate = value;
        this.setUpdated();
    }

    get notes() {
        return this.audit?.notes;
    }

    set notes(value: string | undefined) {
        this.getOrStartTransaction().notes = value;
        this.setUpdated();
    }

    get user() {
        return this.audit?.userId;
    }

    get userInputDate() {
        return this.audit?.userInputDate;
    }

    get owners() {
        return this.audit?.owners;
    }

    set owners(value: string[] | undefined) {
        if (value && value.length === 0) value = undefined;
        this.getOrStartTransaction().owners = value;
        this.setUpdated()
    }

    get teamOwners() {
        return testTeamHandler.ownersOf(this.team);
    }

    get displayOwners() {
        return displayOwners(this.owners, this.teamOwners);
    }

    get ownersInherited() {
        return ownersInherited(this.owners, this.teamOwners);
    }

    get customers() {
        return this.audit?.customers;
    }

    set customers(value: string[] | undefined) {
        if (value && value.length === 0) value = undefined;
        this.getOrStartTransaction().customers = value;
        this.setUpdated()
    }

    get notification() {
        return this.getNotification(this.stream);
    }

    getNotification(stream: string) {
        return this.audit?.notifications?.get(stream);
    }

    setNotification(stream: string, value: string | undefined) {
        const audit = this.getOrStartTransaction();
        if (!value) {
            if (audit.notifications) {
                audit.notifications.delete(stream);
                if (audit.notifications.size === 0) {
                    audit.notifications = undefined;
                }
            }
            // a mute without a workflow could not be removed from the UI
            this.setNotificationMuted(stream, false);
        } else {
            if (!audit.notifications) {
                audit.notifications = new Map();
            }
            audit.notifications.set(stream, value);
        }
        this.setUpdated()
    }

    get isNotificationMuted(): boolean {
        return this.isNotificationMutedIn(this.stream);
    }

    isNotificationMutedIn(stream: string): boolean {
        return !!this.audit?.mutedNotificationStreams?.has(stream);
    }

    setNotificationMuted(stream: string, value: boolean) {
        const audit = this.getOrStartTransaction();
        if (!value) {
            if (audit.mutedNotificationStreams) {
                audit.mutedNotificationStreams.delete(stream);
                if (audit.mutedNotificationStreams.size === 0) {
                    audit.mutedNotificationStreams = undefined;
                }
            }
        } else {
            if (!audit.mutedNotificationStreams) {
                audit.mutedNotificationStreams = new Set();
            }
            audit.mutedNotificationStreams.add(stream);
        }
        this.setUpdated();
    }

    // Streams with a workflow or a mute, staged edits included
    get notificationStreams(): string[] {
        return Array.from(TestHealthItem.notificationStreamsOf(this.audit));
    }

    // Streams whose workflow or mute differs from the last posted audit
    get editedNotificationStreams(): string[] {
        const staged = this.transientCopy;
        if (!staged) return [];
        const posted = this.handler.testAudits.get(this.nameRef)?.getLatest();
        const streams = new Set([...TestHealthItem.notificationStreamsOf(staged), ...TestHealthItem.notificationStreamsOf(posted)]);
        return Array.from(streams).filter(stream =>
            staged.notifications?.get(stream) !== posted?.notifications?.get(stream)
            || !!staged.mutedNotificationStreams?.has(stream) !== !!posted?.mutedNotificationStreams?.has(stream));
    }

    private static notificationStreamsOf(audit?: TestAudit): Set<string> {
        return new Set([...(audit?.notifications?.keys() ?? []), ...(audit?.mutedNotificationStreams ?? [])]);
    }

    linkRecipeIds(ids: Iterable<string>) {
        this.recipeIds = Array.from(ids);
    }

    async fetchRecipes() {
        if (this.recipeIds && this.recipeIds.length) {
            await this.handler.queryRecipes(this.nameRef, this.recipeIds);
            this.cached_recipes = undefined;
        }
    }

    private cached_recipes?: TestRecipeRef[];
    private recipeIds?: string[];
    get recipes() {
        if (!this.recipeIds) return;
        if (!this.cached_recipes) {
            this.cached_recipes = this.nameRef.recipeRefs?.keys().filter(r => r.streamId === this.stream).toArray();
        }
        if (!this.cached_recipes || !this.cached_recipes.length) return;
        return this.cached_recipes;
    }

    get fetchingRecipes() {
        return this.handler.queryRecipesLoading;
    }

    getAsArray(usersInfo?: UsersInfoCache): string[] {
        return [
            this.name,
            this.stream,
            this.health.toString(),
            this.timings?.latestCompletedRun?.toISOString() ?? "",
            this.cadence.toString(),
            this.team ?? "",
            this.profile ?? "",
            this.harness ?? "",
            this.intent ?? "",
            this.notes ?? "",
            this.displayOwners?.map(o => usersInfo?.getInfo(o)?.name ?? o).join(", ") ?? "",
            this.customers?.map(c => usersInfo?.getInfo(c)?.name ?? c).join(', ') ?? "",
            this.notification ?? "",
            this.underAudit.toString(),
            this.lastAuditDate?.toISOString() ?? "",
            usersInfo?.getInfo(this.user)?.name ?? this.user ?? "",
            this.userInputDate?.toISOString() ?? "",
        ];
    }
    
    static getFields() {
        return [
            'Name',
            'Stream',
            'Health',
            'Latest Completed Run',
            'Cadence',
            'Team',
            'Profile',
            'Harness',
            'Intent',
            'Notes',
            'Owners',
            'Customers',
            'Notification',
            'Under Audit',
            'Last Audit Date',
            'User',
            'User Input Date',
        ];
    }
}

export class UsersInfoCache {
    constructor() {
        this.cache = new Map();
        makeObservable(this);
    }

    @observable
    usersUpdated: number = 0;
    @action
    private setUsersUpdated() {
        this.usersUpdated++;
    }
    subscribeUpdate() {
        if (this.usersUpdated) { }
    }

    async fetchUsersInfo(userIds: string[]) {
        const missingUserIds = (new Set(userIds)).keys().filter(id => !this.cache.has(id)).toArray();
        if (missingUserIds.length > 0) {
            await getUsersInfo(missingUserIds).then((users) => {
                users.forEach(user => this.cache.set(user.id, user));
            });
            missingUserIds.filter(id => !this.cache.has(id)).forEach(id => this.cache.set(id, {id: id, name: "unknown"}));
        }
        // bumped even when nothing was fetched so cells re-read after the audits load
        this.setUsersUpdated();

        return missingUserIds.map(id => this.cache.get(id));
    }

    getInfo(userId?: string) {
        return this.cache.get(userId);
    }

    private cache : Map<string | undefined, GetUserResponse>;
}

// shared by the views and the hover card
export const usersInfoCache = new UsersInfoCache();
