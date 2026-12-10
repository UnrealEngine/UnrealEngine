// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { action, makeObservable, observable, runInAction, when } from "mobx";
import { TestNameRef, TestPhaseRef, TestSessionResult, TestDataVersionRegistrar, defaultQueryWeeks, MetadataRef } from "./testData";
import { TestPhaseOutcome, createTestIssueExternalIssue, CreateTestIssueExternalIssueRequest, getTestIssueExternalIssues } from "./api";
import { CreateExternalIssueResponse, GetExternalIssueResponse } from "horde/backend/Api";
import dashboard from "horde/backend/Dashboard";

type TestIssueId = string;
type TestId = string;
type PhaseId = string;

export class TestPhaseOutcomeEntry {
    constructor(streamId: string, outcome: TestPhaseOutcome, fingerprint?: string, commitId?: string, testDataId?: string) {
        this.streamId = streamId;
        this.outcome = outcome;
        this.errorFingerprint = fingerprint;
        this.commitId = commitId;
        this.testDataId = testDataId;
        this.isCurrent = false;
    }

    streamId: string;
    errorFingerprint?: string;
    outcome: TestPhaseOutcome;
    commitId?: string;
    testDataId?: string;
    isCurrent: boolean;
}

export class TestPhaseOutcomeChain {
    constructor(streamId: string, phase: TestPhaseRef, meta?: MetadataRef) {
        this.streamId = streamId;
        this.phase = phase;
        this.meta = meta;
        this._chain = [];
    }

    addEntry(streamId: string, outcome: TestPhaseOutcome, fingerprint?: string, commitId?: string, testDataId?: string) {
        const entry = new TestPhaseOutcomeEntry(streamId, outcome, fingerprint, commitId, testDataId);
        entry.isCurrent = streamId === this.streamId;
        this._chain.push(entry);
    }

    get chain() {
        return this._chain;
    }

    streamId: string;
    phase: TestPhaseRef;
    meta?: MetadataRef;
    private _chain: TestPhaseOutcomeEntry[];
}

export class TestIssue {
    constructor(errorFingerprints: string[], id?: string, startDate?: Date) {
        this.id = id;
        this.errorFingerprints = errorFingerprints;
        this.startDate = startDate ?? new Date();
        makeObservable(this)
    }

    clone(): TestIssue {
        const clone = Object.assign(Object.create(Object.getPrototypeOf(this)), this);
        clone.errorFingerprints = this.errorFingerprints?.slice();
        clone.jobIssueIds = this.jobIssueIds?.slice();
        clone.phases = this.phases?.slice();
        return clone;
    }

    matchFingerprint(errorFingerprint: string): boolean {
        return this.errorFingerprints.some(e => e === errorFingerprint);
    }

    matchPhase(phaseId: string): boolean {
        return this.phases?.some(p => p.phaseId === phaseId) ?? false;
    }

    matchTest(testId: string): boolean {
        return this.phases?.some(p => p.testId === testId) ?? false;
    }

    isMatch(errorFingerprint: string, phaseIds: string[]) {
        return this.matchFingerprint(errorFingerprint) && phaseIds.some(p => this.matchPhase(p));
    }

    isExactMatch(errorFingerprint: string, phaseIds: string[]) {
        return this.matchFingerprint(errorFingerprint) && phaseIds.every(p => this.matchPhase(p));
    }


    get isProxy() { return isTestIssueProxy(this) }
    get key() { return this.id ?? this.errorFingerprints.at(0)! }
    get displayName() {
        if (!!this.externalIssueKey) {
            return this.externalIssueKey;
        }
        if (this.jobIssueIds && this.jobIssueIds.length > 0) {
            return this.jobIssueIds[0].toString();
        }
        if (this.errorFingerprints.length === 1) {
            return `!${this.errorFingerprints[0]}`;
        }
        return this.errorFingerprints.map(f => '!' + f.slice(0, 2)).join(', ');
    }
    get status() { return getTestIssueStatus(this) }

    id?: TestIssueId;
    errorFingerprints: string[];
    startDate: Date;
    summary?: string;
    notes?: string;
    jobIssueIds?: number[];
    externalIssueKey?: string;
    phases?: { testId: TestId; phaseId: PhaseId }[];

    @observable
    updated: number = 0;

    @action
    setUpdated() { this.updated++ }
    subscribeUpdated() { if (this.updated) { } }
    async commit() { this.setUpdated(); return true } /** harmonize with TestIssueProxy interface */
}

export abstract class TestIssueProxy {
    constructor(item: TestIssue, storage?: ITestIssueData) {
        this._item = item;
        this._storage = storage;
        makeObservable(this);
    }

    abstract post(newEntry?: TestIssue): Promise<boolean>;
    abstract get version(): number;

    async commit(): Promise<boolean> {
        if (!this._transient) {
            console.error(`Tried to post Test issue ${this.displayName} without any changes`);
            return false;
        }

        const result = await this.post(this._transient);
        if (result) this._transient = undefined;
        return result;
    }

    revert() {
        if (this.isDirty) this.setUpdated();
        this._transient = undefined;
    }

    // keeps this instance live, a pending edit stays staged
    reload(item: TestIssue) {
        this._item = item;
        this.setUpdated();
    }

    protected _getOrCreateTransient() {
        if (!this._transient) this._transient = this._item.clone();
        return this._transient;
    }

    cloneIssue(): TestIssue {
        return this._item.clone();
    }

    async disband(): Promise<boolean> {
        this.phases = [];
        const result = await this.commit();
        result && this.setUpdated();
        return result;
    }

    get isDirty() {
        return !!this._transient;
    }

    get id() { return this._item.id }
    get errorFingerprints() { return (this._transient ?? this._item).errorFingerprints }
    get startDate() { return this._item.startDate }
    get summary() { return (this._transient ?? this._item).summary}
    get notes() { return (this._transient ?? this._item).notes }
    get jobIssueIds() { return (this._transient ?? this._item).jobIssueIds }
    get externalIssueKey() { return (this._transient ?? this._item).externalIssueKey }
    get phases() { return (this._transient ?? this._item).phases }
    get displayName() { return (this._transient ?? this._item).displayName }

    set errorFingerprints(value: string[]) { this._getOrCreateTransient().errorFingerprints = value; this.setUpdated(); }
    set jobIssueIds(value: number[] | undefined) { this._getOrCreateTransient().jobIssueIds = value; this.setUpdated(); }
    set summary(value: string | undefined) { this._getOrCreateTransient().summary = value; this.setUpdated(); }
    set notes(value: string | undefined) { this._getOrCreateTransient().notes = value; this.setUpdated(); }
    set externalIssueKey(value: string | undefined) { this._getOrCreateTransient().externalIssueKey = value; this.setUpdated(); }
    set phases(value: {phaseId: string, testId: string}[] | undefined) { this._getOrCreateTransient().phases = value; this.setUpdated(); }

    matchFingerprint(errorFingerprint: string): boolean {
        return (this._transient ?? this._item).matchFingerprint(errorFingerprint);
    }

    matchPhase(phaseId: string): boolean {
        return (this._transient ?? this._item).matchPhase(phaseId);
    }

    matchTest(testId: string): boolean {
        return (this._transient ?? this._item).matchTest(testId);
    }

    isMatch(errorFingerprint: string, phaseIds: string[]) {
        return (this._transient ?? this._item).isMatch(errorFingerprint, phaseIds);
    }

    isExactMatch(errorFingerprint: string, phaseIds: string[]) {
        return (this._transient ?? this._item).isExactMatch(errorFingerprint, phaseIds);
    }

    get isProxy() { return isTestIssueProxy(this) }
    get status() { return getTestIssueStatus(this) }
    get key() { return (this._transient ?? this._item).key }

    protected _item: TestIssue;
    protected _transient?: TestIssue;
    protected _storage?: ITestIssueData;

    @observable
    updated: number = 0;

    @action
    setUpdated() { this.updated++ }
    subscribeUpdated() { if (this.updated) { } }
}

export type TestIssueType = TestIssue | TestIssueProxy;
export const isTestIssueProxy = (item: TestIssueType): item is TestIssueProxy => !!(item as TestIssueProxy).version;
const getTestIssueStatus = (item: TestIssueType): string => {
    if (!!item.externalIssueKey) {
        const externalIssue = testIssueHandler.getExternalIssue(item.externalIssueKey);
        return externalIssue?.resolutionName ?? externalIssue?.statusName ?? dashboard.externalIssueService?.name ?? "Tracked";
    }
    if (item.jobIssueIds && item.jobIssueIds.length > 0) {
        return 'Open';
    }
    if (!item.isProxy) {
        return 'New';
    }
    return 'Ack';
}

export class MapSet<U> {
    constructor() { }

    get(key: string): Set<U> {
        let value: Set<U> | undefined = this._map.get(key);
        if (!value) {
            value = new Set<U>();
            this._map.set(key, value);
        } 
        return value;
    }

    has(key: string): boolean {
        return this._map.has(key);
    }

    delete(key: string): boolean {
        return this._map.delete(key);
    }

    entries() { return this._map.entries() }
  
    filter(predicate: (item: [string, Set<U>]) => boolean) {
        return Array.from(this._map).filter(predicate);
    }

    private _map: Map<string, Set<U>> = new Map();
}

export interface ITestIssueData {

    indexTestIssue(issue: TestIssueProxy);
    unindexTestIssue(issue: TestIssueProxy, phases?: { testId: TestId; phaseId: PhaseId }[]);
    getTestIssue(id: TestIssueId): TestIssueProxy | undefined;

}

async function executeInChunks<T, U>(
        items: T[],
        fn: (item: T) => Promise<U>,
        concurrency: number,
        onError?: (item: T, reason: unknown) => void
    ): Promise<U[]> {
    const results: any[] = [];
    const executing: Promise<void>[] = [];

    for (const item of items) {
        const promise = fn(item)
            .then(result => { results.push(result); })
            .catch(reason => { onError?.(item, reason) })
            .finally(() => { executing.splice(executing.indexOf(promise), 1) });

        executing.push(promise);

        if (executing.length >= concurrency) {
            await Promise.race(executing);
        }
    }

    await Promise.all(executing);
    return results;
}

class TestIssueHandler implements ITestIssueData {

    constructor() {
        makeObservable(this);
    }

    // returns the ids it indexed, undefined when nothing was fetched
    async query(tests?: TestNameRef[], phases?: TestPhaseRef[], fingerprints?: string[]): Promise<TestIssueId[] | undefined> {

        if (!tests?.length && !phases?.length && !fingerprints?.length) {
            console.error("Can't query test issues without test id, phase id or error fingerprint.");
            return;
        }

        if (this.queryLoading) {
            await when(() => !this.queryLoading);
        }

        const toFetchTests = !!tests? Array.from((new Set(tests)).difference(this._fetchedTests)) : undefined;
        const toFetchPhases = !!phases? Array.from((new Set(phases)).difference(this._fetchedPhases)) : undefined;

        if (!toFetchTests?.length && !toFetchPhases?.length && !fingerprints?.length) {
            // everything was already fetched
            return;
        }

        const queryWeeks = defaultQueryWeeks;
        const indexed: TestIssueId[] = [];

        this.setQueryLoading(true);

        try {
            for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
                console.debug(`Fetching from version ${fetcherVersion.version} test issues`)
                indexed.push(...await fetcherVersion.fetchTestIssues(this, queryWeeks, toFetchTests, toFetchPhases, fingerprints));
            }

            if (!phases) {
                tests?.forEach(test => this._fetchedTests.add(test));
            }
            phases?.forEach(phase => this._fetchedPhases.add(phase));

            this.setIndexUpdated();
        } finally {
            this.setQueryLoading(false);
        }

        return indexed;
    }

    // fetch and index a single test issue by id, not time-windowed like query()
    async queryTestIssue(issueId: TestIssueId): Promise<TestIssueProxy | undefined> {

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            try {
                const issue = await fetcherVersion.fetchTestIssue(this, issueId);
                if (issue) {
                    this.setIndexUpdated();
                    return issue;
                }
            } catch (reason) {
                console.debug(`Failed to fetch test issue ${issueId} from version ${fetcherVersion.version}: ${reason}`);
            }
        }

        return undefined;
    }

    async post(issue: TestIssue, test: TestNameRef) {
        const version = test.version;

        const fetcher = TestDataVersionRegistrar.manifest.find(f => f.version === version);
        if (!fetcher) {
            console.error(`No matching fetcher version ${version} for posting issue`);
            return;
        }

        return await fetcher.postNewTestIssue(this, issue);
    }

    async createExternalIssue(request: CreateTestIssueExternalIssueRequest): Promise<CreateExternalIssueResponse> {
        return await createTestIssueExternalIssue(request);
    }

    getExternalIssue(key?: string): GetExternalIssueResponse | undefined {
        return !key? undefined : this._externalIssues.get(key);
    }

    // fetch once per key and cache for the session; failed keys are un-claimed so a later refresh can retry them
    // force refetches cached keys and only notifies when a status or resolution changed
    async queryExternalIssues(streamId: string, keys: string[], force?: boolean) {
        const toFetch = Array.from(new Set(keys)).filter(key => force || !this._fetchedExternalIssueKeys.has(key));
        if (!toFetch.length) {
            return;
        }

        toFetch.forEach(key => this._fetchedExternalIssueKeys.add(key));

        try {
            const results = await getTestIssueExternalIssues(streamId, toFetch);
            let changed = !force;
            results.forEach(result => {
                const previous = this._externalIssues.get(result.key);
                const differs = !previous || previous.statusName !== result.statusName || previous.resolutionName !== result.resolutionName;
                // an unchanged ticket keeps its object so observers of it don't re-render
                if (differs) runInAction(() => this._externalIssues.set(result.key, result));
                changed ||= differs;
            });
            if (changed) this.setExternalIssuesUpdated();
        } catch (reason) {
            // keep a cached key claimed, a failed forced refetch must not trigger a plain refetch
            toFetch.forEach(key => { if (!this._externalIssues.has(key)) this._fetchedExternalIssueKeys.delete(key) });
            console.error(`Failed to query external issue state: ${reason}`);
        }
    }

    async queryLatestOutcomes(streamIds: string[], phases: TestPhaseRef[]) {
        if (phases.length === 0 || streamIds.length === 0) {
            return;
        }
        const version = phases[0].version;

        const queryWeeks = defaultQueryWeeks;

        const fetcher = TestDataVersionRegistrar.manifest.find(f => f.version === version);
        if (!fetcher) {
            console.error(`No matching fetcher version ${version} for phase outcomes`);
            return;
        }

        // held across all streams so the flag doesn't drop between them; cache-only calls never start it
        let began = false;
        try {
            for(const streamId of streamIds) {
                const key = (phase: TestPhaseRef) => `${streamId}|${phase.id}`;
                const phasesPending = phases.filter(phase => !this._fetchedPhaseOutcomes.get(phase.id)?.some(o => o.streamId === streamId) );
                // phases already being fetched by another caller are awaited, not refetched
                const waits = phasesPending.map(p => this._outcomeFetchesPending.get(key(p))).filter((p): p is Promise<void> => !!p);
                const phasesToFetched = phasesPending.filter(phase => !this._outcomeFetchesPending.has(key(phase)));
                if (phasesToFetched.length > 0) {
                    if (!began) {
                        this.beginOutcomeFetch();
                        began = true;
                    }
                    const fetchPromise = (async () => {
                        const failedFetches = new Set<TestPhaseRef>();
                        const results = await executeInChunks(
                            phasesToFetched,
                            (phase: TestPhaseRef) => fetcher.fetchPhaseLatestOutcomes(streamId, phase, queryWeeks),
                            10,
                            (phase) => failedFetches.add(phase)
                        );

                        results.forEach(outcomes => {
                            if (outcomes.length > 0) {
                                const phase = outcomes[0].phase;
                                const cachedOutcomes = (this._fetchedPhaseOutcomes.get(phase.id) ?? []).filter(o => o.streamId !== streamId);
                                this._fetchedPhaseOutcomes.set(phase.id, cachedOutcomes.concat(outcomes));
                            }
                        });

                        // Phases with no results for this stream (e.g. not run in latest) get an
                        // Unknown-outcome chain so they are not re-queried forever. Failed fetches stay uncached to be retried.
                        phasesToFetched.forEach(phase => {
                            if (failedFetches.has(phase)) return;
                            const cached = this._fetchedPhaseOutcomes.get(phase.id);
                            if (!cached?.some(o => o.streamId === streamId)) {
                                const chain = new TestPhaseOutcomeChain(streamId, phase);
                                chain.addEntry(streamId, TestPhaseOutcome.Unknown);
                                this._fetchedPhaseOutcomes.set(phase.id, (cached ?? []).concat(chain));
                            }
                        });
                        this.setOutcomesArrived();
                    })().finally(() => phasesToFetched.forEach(p => this._outcomeFetchesPending.delete(key(p))));
                    phasesToFetched.forEach(p => this._outcomeFetchesPending.set(key(p), fetchPromise));
                    await fetchPromise;
                }
                // waiters swallow errors, the owner's call still rejects
                if (waits.length) await Promise.all(waits.map(w => w.catch(() => {})));
            }
        } finally {
            if (began) this.endOutcomeFetch();
        }
    }

    // counted so overlapping queries can't clear each other's loading flag
    private beginOutcomeFetch() {
        this._outcomeFetchesInFlight++;
        this.setQueryPhaseOutcomesLoading(true);
    }

    private endOutcomeFetch() {
        this._outcomeFetchesInFlight--;
        this.outcomesVersion++;
        this.setQueryPhaseOutcomesLoading(this._outcomeFetchesInFlight > 0);
    }

    // bumped whenever cached phase outcomes change, so derived caches can invalidate
    outcomesVersion = 0;

    // drop the caches guarding a re-query, refetch, prune what the server dropped
    async refreshTest(test: TestNameRef, phaseIds?: string[], streamId?: string) {

        this.invalidatePhaseOutcomes(phaseIds, streamId);
        this._fetchedTests.delete(test);

        const previousIssueIds = new Set(this.testIssuesByTestId.get(test.id));
        const indexed = await this.query([test]);

        // only prune on a real fetch
        if (indexed) {
            previousIssueIds.difference(new Set(indexed)).forEach(id => this.dropTestIssue(id, test.id));
        }

        this.setIndexUpdated();
    }

    // scoped to one stream, dropping all of them multiplies the per phase requests
    private invalidatePhaseOutcomes(phaseIds?: string[], streamId?: string) {
        if (!streamId) return;
        this.outcomesVersion++;
        phaseIds?.forEach(phaseId => {
            const kept = this._fetchedPhaseOutcomes.get(phaseId)?.filter(o => o.streamId !== streamId);
            if (!kept?.length) {
                this._fetchedPhaseOutcomes.delete(phaseId);
            } else {
                this._fetchedPhaseOutcomes.set(phaseId, kept);
            }
        });
    }

    // an issue may cover several tests, so only this test's links go
    private dropTestIssue(issueId: TestIssueId, testId: TestId) {
        const issue = this.testIssues.get(issueId);
        this.testIssuesByTestId.get(testId).delete(issueId);
        issue?.phases?.forEach(phase => {
            if (phase.testId === testId) this.testIssuesByPhaseId.get(phase.phaseId).delete(issueId);
        });
        if (!issue?.phases?.some(p => p.testId !== testId)) {
            this.testIssues.delete(issueId);
        }
    }

    getTestIssue(issueId: TestIssueId) {
        return this.testIssues.get(issueId);
    }

    getAllIssuesByTestId(testId: string) {
        return Array.from(this.testIssuesByTestId.get(testId)).map(i => this.testIssues.get(i)).filter(i => !!i);
    }

    getAllIssuesByPhaseId(phaseId: string) {
        return Array.from(this.testIssuesByPhaseId.get(phaseId)).map(i => this.testIssues.get(i)).filter(i => !!i);
    }

    // test level match, phases are not validated (needs phase refs)
    matchLatestFingerprints(testId: string, fingerprints: Set<string>): { knownIssues: TestIssueType[]; unacknowledged: string[] } {
        if (!fingerprints.size) return { knownIssues: [], unacknowledged: [] };
        const knownIssues = this.getAllIssuesByTestId(testId).filter(i => i.errorFingerprints.some(f => fingerprints.has(f)));
        const knownFingerprints = new Set(knownIssues.flatMap(i => i.errorFingerprints));
        return { knownIssues, unacknowledged: Array.from(fingerprints).filter(f => !knownFingerprints.has(f)) };
    }

    matchLatestSessions(testId: string, sessions: TestSessionResult[]) {
        const fingerprints = new Set<string>();
        sessions.forEach(session => session.errorFingerprints?.keys().forEach(fp => fingerprints.add(fp)));
        return this.matchLatestFingerprints(testId, fingerprints);
    }

    getAllLatestPhaseOutcomes(phaseIds: string[], streamId?: string) {
        const output: Map<PhaseId, TestPhaseOutcomeChain[]> = new Map();
        phaseIds.forEach(phaseId => {
                const data = this._fetchedPhaseOutcomes.get(phaseId);
                if (!!data) {
                    output.set(phaseId, data.filter(o => !streamId || o.streamId === streamId));
                }
            });
        return output;
    }

    indexTestIssue(issue: TestIssueProxy) {
        if (!issue.id) {
            console.error("Issue has no id");
            return;
        }
        this.testIssues.set(issue.id!, issue);
        issue.phases?.forEach(phase => {
            this.testIssuesByTestId.get(phase.testId).add(issue.id!);
            this.testIssuesByPhaseId.get(phase.phaseId).add(issue.id!);
        });
        this.setIndexUpdated();
    }

    unindexTestIssue(issue: TestIssueProxy, phases: { testId: TestId; phaseId: PhaseId }[]) {
        if (!issue.id) {
            console.error("Issue has no id");
            return;
        }
        if (!issue.phases?.length) {
            // completely remove only if issue has no phase
            this.testIssues.delete(issue.id);
        }
        const touchedTestIds = new Set<string>();
        phases?.forEach(phase => {
            touchedTestIds.add(phase.testId);
            this.testIssuesByPhaseId.get(phase.phaseId).delete(issue.id!);
        });
        touchedTestIds.difference(new Set(issue.phases?.map(p => p.testId)))
            .forEach(testId => {
                this.testIssuesByTestId.get(testId).delete(issue.id!);
            });
        this.setIndexUpdated();
    }

    @observable
    indexUpdated: number = 0;

    @action
    private setIndexUpdated() {
        this.indexUpdated++;
    }
    subscribeToIndexUpdate() {
        if (this.indexUpdated) { }
    }

    @observable
    queryLoading: boolean = false;

    @action
    setQueryLoading(value: boolean) {
        this.queryLoading = value;
    }

    subscribeToQueryLoading() {
        if (this.queryLoading) { }
    }

    @observable
    queryPhaseOutcomesLoading: boolean = false;

    @action
    setQueryPhaseOutcomesLoading(value: boolean) {
        this.queryPhaseOutcomesLoading = value;
    }

    subscribeToQueryPhaseOutcomesLoading() {
        if (this.queryPhaseOutcomesLoading) { }
    }

    // bumped per stored batch of outcomes, so readers can update before the whole query ends
    @observable
    outcomesArrived: number = 0;

    @action
    private setOutcomesArrived() {
        this.outcomesArrived++;
    }

    subscribeToOutcomesArrived() {
        if (this.outcomesArrived) { }
    }

    @observable
    externalIssuesUpdated: number = 0;

    @action
    private setExternalIssuesUpdated() {
        this.externalIssuesUpdated++;
    }

    subscribeToExternalIssuesUpdate() {
        if (this.externalIssuesUpdated) { }
    }

    testIssuesByTestId: MapSet<TestIssueId> = new MapSet();
    testIssuesByPhaseId: MapSet<TestIssueId> = new MapSet();
    testIssues: Map<TestIssueId, TestIssueProxy> = new Map();

    private _fetchedTests: Set<TestNameRef> = new Set();
    private _fetchedPhases: Set<TestPhaseRef> = new Set();
    private _outcomeFetchesInFlight = 0;
    private _outcomeFetchesPending: Map<string, Promise<void>> = new Map();
    private _fetchedPhaseOutcomes: Map<PhaseId, TestPhaseOutcomeChain[]> = new Map();
    // observable so a status read in render tracks its own key, without relying on the update counter
    private _externalIssues = observable.map<string, GetExternalIssueResponse>({}, { deep: false });
    private _fetchedExternalIssueKeys: Set<string> = new Set();

}

export const testIssueHandler = new TestIssueHandler();
