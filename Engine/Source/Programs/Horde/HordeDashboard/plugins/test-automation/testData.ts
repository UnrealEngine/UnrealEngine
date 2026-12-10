// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { isNumber } from '@datadog/browser-core';
import { action, makeObservable, observable, reaction } from 'mobx';
import { JobStepTestDataItem, TestOutcome, TestPhaseOutcome } from './api';
import { projectStore } from 'horde/backend/ProjectStore';
import backend from 'horde/backend';
import { GetArtifactResponse } from 'horde/backend/Api';
import { EventEntry } from './testEventsModel';
import { IPhaseFilter } from './testAutomationCommon';
import { ITestIssueData, TestIssue, TestIssueProxy, TestPhaseOutcomeChain } from './testIssue';
import type { ITestTeamData, TestTeam, TestTeamProxy } from './testTeam';
import { StoreKey, userStorage } from './testAutomationUserStorage';
import { hasSessionDeepLink } from './testAutomationLinks';
import { resolveIssuesParam } from './testAutomationTracker';

export const defaultQueryWeeks = 2;
// volume safety net for the Test Health list's whole-stream fetch, not a statistical sample size
export const defaultMaxTestSessionsPerTest = 1000;
const filterRefreshMS = 200;
export const consecutivePassesThreshold = 4;

type StreamId = string;
type TestId = string;
type MetaId = string;
type TagId = string;
type TestSessionId = string;
type TestDataId = string;
type PhaseKey = string;
type TestRecipeId = string;
type ErrorFingerprintId = string;
type WorkflowId = string;

// TestData Version registration
export interface TestVersionFetcher {

    get version(): number;

    /// fetch stream information and populate stream map
    fetchStreamsInfo(streamMap: Map<string, TestStreamRef>): Promise<void>;

    /// refetch one stream's tests, updating refs in place
    refetchStreamTests(streamRef: TestStreamRef): Promise<void>;

    /// fetch test sessions and populate test status session, optionally restricted to the given tests and capped per (test, metadata) pair
    fetchTestSessions(streamRef: TestStreamRef, status: TestStatus, weeks: number, onAdd?: (session: TestSessionResult) => void, tests?: TestNameRef[], maxSessionsPerTest?: number): Promise<void>;

    /// fetch test data and run the test session details
    fetchTestData(testDataId: TestDataId): Promise<TestSessionDetails | undefined>;

    /// resolve test names by id, independent of any stream context
    fetchTestNames(testIds: string[]): Promise<TestNameRef[]>;

    /// resolve test phase names by test id, independent of any stream context
    fetchTestPhaseNames(testIds: string[]): Promise<Map<string, TestPhaseRef[]>>;

    /// fetch test phase sessions and populate test status phase session
    fetchPhaseSessions(streamRef: TestStreamRef, status: TestMetaStatus, phaseKeys: string[], weeks: number): Promise<boolean>;

    /// fetch test phases and populate test status phase
    fetchTestPhases(status: TestMetaStatus, phaseKeys?: string[]): Promise<void>;

    /// fetch test data information from job and step id
    fetchJobStepTestData(jobId: string, stepId: string): Promise<JobStepTestDataItem[] | undefined>;

    /// fetch test recipes and attached them to their associated test
    fetchTestRecipes(testRef: TestNameRef, recipeIds: TestRecipeId[]): Promise<void>;

    /// fetch test audits associated with a list of tests
    fetchTestAudit(testRefs: TestNameRef[], auditMap: Map<TestNameRef, TestAuditRecords>, weeks?: number): Promise<void>;

    /// fetch test issues associated with a list of tests or phases, returning the ids it indexed
    fetchTestIssues(storage: ITestIssueData, weeks: number, testRefs?: TestNameRef[], phaseRefs?: TestPhaseRef[], fingerprints?: string[]): Promise<string[]>;

    /// fetch a single, already-known test issue by id and index it - unlike fetchTestIssues, not time-windowed
    fetchTestIssue(storage: ITestIssueData, issueId: string): Promise<TestIssueProxy | undefined>;

    /// post a new test issue
    postNewTestIssue(storage: ITestIssueData, issue: TestIssue): Promise<TestIssueProxy | undefined>;

    /// fetch the registered test teams and index them
    fetchTestTeams(storage: ITestTeamData): Promise<void>;

    /// register a test team, the proxy comes back either way: id on success, lastError on failure
    postNewTestTeam(storage: ITestTeamData, team: TestTeam): Promise<TestTeamProxy>;

    /// fetch phase latest outcomes
    fetchPhaseLatestOutcomes(streamId: string, phase: TestPhaseRef, weeks: number): Promise<TestPhaseOutcomeChain[]>;

}

export class TestDataVersionRegistrar {

    private static _manifest: TestVersionFetcher[] = [];

    static register(fetcher: TestVersionFetcher) {
        if (TestDataVersionRegistrar._manifest.find(f => f.version === fetcher.version)) {
            console.warn(`TestData fetcher version ${fetcher.version} already registered`);
        } else {
            TestDataVersionRegistrar._manifest.push(fetcher);
        }
    }

    static get manifest(): ReadonlyArray<TestVersionFetcher> {
        return TestDataVersionRegistrar._manifest;
    }

}

// resolves test/phase names by id across the registered fetchers, with no stream context required
class TestNameHandler {

    async queryTestNames(testIds: string[]): Promise<Map<string, TestNameRef>> {
        const toFetch = testIds.filter(id => !this._names.has(id));
        if (toFetch.length) {
            for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
                try {
                    const refs = await fetcherVersion.fetchTestNames(toFetch);
                    refs.forEach(ref => this._names.set(ref.id, ref));
                } catch (reason) {
                    console.debug(`Failed to fetch test names from version ${fetcherVersion.version}: ${reason}`);
                }
            }
        }
        return new Map(testIds.filter(id => this._names.has(id)).map(id => [id, this._names.get(id)!]));
    }

    async queryTestPhaseNames(testIds: string[]): Promise<Map<string, TestPhaseRef[]>> {
        const toFetch = testIds.filter(id => !this._phases.has(id));
        if (toFetch.length) {
            for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
                try {
                    const phases = await fetcherVersion.fetchTestPhaseNames(toFetch);
                    phases.forEach((refs, testId) => this._phases.set(testId, refs));
                } catch (reason) {
                    console.debug(`Failed to fetch test phase names from version ${fetcherVersion.version}: ${reason}`);
                }
            }
        }
        return new Map(testIds.filter(id => this._phases.has(id)).map(id => [id, this._phases.get(id)!]));
    }

    private _names: Map<string, TestNameRef> = new Map();
    private _phases: Map<string, TestPhaseRef[]> = new Map();
}

export const testNameHandler = new TestNameHandler();

export class PhaseSessionResult {
    constructor(id: string, start: Date, duration: number, commitId: string, commitOrder: number, sessionId: string, phaseRef: string, metadataId: string, streamId: string, outcome: TestPhaseOutcome) {
        this.id = id;
        this.sessionId = sessionId;
        this.commitId = commitId;
        this.commitOrder = commitOrder;
        this.start = start;
        this.duration = duration;
        this.streamId = streamId;
        this.metadataId = metadataId;
        this.phaseRef = phaseRef;
        this.outcome = outcome;
    }

    id: string;
    streamId: string;
    metadataId: string;
    sessionId: string;
    commitId: string;
    commitOrder: number;
    duration: number;
    start: Date;
    phaseRef: string;
    outcome: TestPhaseOutcome;
    jobId?: string;
    stepId?: string;
    hasWarning?: boolean;
    errorFingerprint?: ErrorFingerprintId;
    tagIds?: TagId[];
}

export class TestSessionResult {
    constructor(id: string, start: Date, duration: number, commitId: string, commitOrder: number, nameRef: string, metadataId: string, streamId: string, outcome: TestOutcome, testDataId?: string) {
        this.id = id;
        this.start = start;
        this.duration = duration;
        this.commitId = commitId;
        this.commitOrder = commitOrder;
        this.nameRef = nameRef;
        this.metadataId = metadataId;
        this.streamId = streamId;
        this.outcome = outcome;
        this.testDataId = testDataId;
        this.phasesSucceededCount = 0;
        this.phasesFailedCount = 0;
        this.phasesUnspecifiedCount = 0;
    }

    get artifacts(): ArtifactFactory | undefined {
        if (!this._artifactFactory && this.jobId && this.stepId) {
            this._artifactFactory = new ArtifactFactory(this.jobId, this.stepId);
        }
        return this._artifactFactory;
    }

    id: TestSessionId;
    start: Date;
    duration: number;
    commitId: string;
    commitOrder: number;
    nameRef: TestId;
    metadataId: MetaId;
    streamId: StreamId
    outcome: TestOutcome;
    phasesSucceededCount: number;
    phasesFailedCount: number;
    phasesUnspecifiedCount: number;
    jobId?: string;
    stepId?: string;
    testDataId?: string;
    tagIds?: TagId[];
    recipeId?: TestRecipeId;
    errorFingerprints?: Map<ErrorFingerprintId, PhaseKey[]>;

    private _artifactFactory?: ArtifactFactory;
}

export class TestSessionStatus {
    constructor(test: TestNameRef) {
        this.test = test;
        this.history = [];
        this.phaseHistories = new Map();
    }

    addSession(session: TestSessionResult) {
        if (this.history.some(s => s.id === session.id)) return;
        this.history.push(session);
    }

    // phase histories are kept
    resetHistory() {
        this.history = [];
    }

    resetPhaseHistories() {
        this.phaseHistories.clear();
    }

    // put back what resetHistory dropped, for a pass that failed
    restoreHistory(history: TestSessionResult[]) {
        this.history = history;
    }

    getLastSession(): TestSessionResult | undefined {
        if (!this.history.length) {
            return;
        }
        return this.history[0];
    }

    getPreviousSession(session: TestSessionResult): TestSessionResult | undefined {
        const index = this.history.indexOf(session);
        if (index === -1) return;
        if (index + 1 === this.history.length) return;

        return this.history[index + 1];
    }

    sortSessions() {
        /// sort session history by commit order descending
        this.history.sort((a, b) => {
            if (b.commitOrder !== a.commitOrder) {
                return b.commitOrder - a.commitOrder;
            }
            // if commitOrder is equal, sort by date descending
            return b.start.getTime() - a.start.getTime();
        });
    }

    addPhaseSession(phaseKey: PhaseKey, session: PhaseSessionResult) {
        if (!this.phaseHistories.has(phaseKey)) {
            this.phaseHistories.set(phaseKey, []);
        }
        const history = this.phaseHistories.get(phaseKey)!;
        if (history.some(s => s.id === session.id)) return;
        history.push(session);
    }

    getPhaseSessions(phaseKey: PhaseKey): PhaseSessionResult[] | undefined {
        if (!this.phaseHistories.get(phaseKey)?.length) {
            return;
        }
        return this.phaseHistories.get(phaseKey)!;
    }

    sortPhaseSessions(phaseId: string) {
        /// sort phase session history by commit order descending, then by date descending
        this.phaseHistories.get(phaseId)?.sort((a, b) => {
            if (b.commitOrder !== a.commitOrder) {
                return b.commitOrder - a.commitOrder;
            }
            // if commitOrder is equal, sort by date descending
            return b.start.getTime() - a.start.getTime();
        });
    }

    includeTags(tags: TestTagRef[]): boolean {
        const sessionTagIds = this.getLastSession()?.tagIds;
        return !!sessionTagIds && tags.some(tag => sessionTagIds.some(tagId => tag.id === tagId));
    }

    history: TestSessionResult[];
    phaseHistories: Map<PhaseKey, PhaseSessionResult[]>;
    test: TestNameRef;
}

export type Metadata = { [Key in string]: string | undefined };
export type MetadataFilter = Map<string, string[]>;

// filter value matching tests missing the meta key
export const NoMetaValue = "_none_";

// query states
export type TestDataState = {
    stream?: string;
    tests?: string[];
    tags?: string[];
    metadata?: MetadataFilter;
    testmeta?: MetadataFilter;
    weeks?: number;
}
const testDataStateToString = (state: TestDataState) => {
    // Canonical, collision-free key for filter-state equality. JSON quoting removes the
    // field/in-field delimiter ambiguity of a flat comma-join; sorting makes it order-independent.
    const mapToCanonical = (m?: MetadataFilter) =>
        m?.entries().map(([k, v]) => [k, [...v].sort()] as [string, string[]]).toArray().sort((a, b) => a[0].localeCompare(b[0]));
    return JSON.stringify({
        stream: state.stream,
        tests: state.tests ? [...state.tests].sort() : undefined,
        tags: state.tags ? [...state.tags].sort() : undefined,
        metadata: mapToCanonical(state.metadata),
        testmeta: mapToCanonical(state.testmeta),
        weeks: state.weeks,
    });
}

export class TestTagRef {
    constructor(id: string, name: string, version: number) {
        this.id = id;
        this.name = name;
        this.version = version;
        this.lowerName = this.name.toLowerCase();
    }

    isMatch(toMatch: string): boolean {
        return toMatch === this.lowerName;
    }

    id: TagId;
    name: string;
    version: number;

    private lowerName: string;
}

export class TestPhaseRef {
    constructor(id: string, key: string, name: string, version: number) {
        this.id = id;
        this.key = key;
        this.name = name;
        this.version = version;
        this.lowerName = this.name.toLowerCase();
    }

    isMatch(toMatch: string): boolean {
        return toMatch.charAt(0) === '@'? this.lowerName === toMatch.substring(1) : this.lowerName.includes(toMatch);
    }

    updateTags(tags: TestTagRef[]) {
        const newTags = new Set<TestTagRef>(tags);
        this.tagRefs = this.tagRefs? this.tagRefs.union(newTags) : newTags;
    }

    includesTags(toMatch: string[]): boolean {
        return toMatch.every(tag => this.tagRefs?.values().some(r => r.isMatch(tag)));
    }

    id: string;
    name: string;
    key: string;
    version: number;
    tagRefs?: Set<TestTagRef>;

    private lowerName: string;
}

export class DeviceRef {
    constructor(name: string, logPath?: string, metadata?: Metadata, version?: number) {
        this.name = name;
        this.version = version ?? 0;
        this.logPath = logPath;
        this.metadata = metadata ?? {};
    }

    isSame(other: DeviceRef): boolean {

        if (this.name === other.name)
        {
            const metaKeys = new Set(Object.keys(this.metadata));
            const otherMetaKeys = new Set(Object.keys(other.metadata));
            if (metaKeys.size === otherMetaKeys.size && metaKeys.difference(otherMetaKeys).size === 0) {
                const metaValues = new Set(Object.values(this.metadata));
                const otherMetaValues = new Set(Object.values(other.metadata));
                return metaValues.difference(otherMetaValues).size === 0;
            }
        }

        return false;
    }

    name: string;
    version: number;
    logPath?: string;
    metadata: Metadata;
}

export abstract class TestPhaseStatus implements IPhaseFilter {
    constructor (key: string, name: string, start: Date, duration: number, devices: DeviceRef[], outcome: TestPhaseOutcome, sessionDetails: TestSessionDetails) {
        this.key = key;
        this._name = name;
        this._start = start;
        this._duration = duration;
        this.devices = devices;
        this.outcome = outcome;
        this._sessionDetails = sessionDetails;
    }

    associateSession(phaseSessions?: PhaseSessionResult[], testSessionId?: string) {
        if (!testSessionId) return;
        this.session = phaseSessions?.find(s => s.sessionId === testSessionId);
    }

    isMatch(names: string[], outcomes?: Set<TestPhaseOutcome>, tags?: string[], errorFingerprints?: string[]) {
        if (!!outcomes && !outcomes.has(this.outcome)
            && (!outcomes.has(TestPhaseOutcome.Warning) || this.outcome !== TestPhaseOutcome.Success || !this.hasWarning)) /** allow filtering of success but with warning */
                return false;
        const lowerTags = this.tags?.map(t => t.toLowerCase());
        if (!!tags && (!lowerTags || !lowerTags.some((t) => tags.includes(t)))) return false;
        if (!!errorFingerprints && (!this.errorFingerprint || !errorFingerprints.some((f) => this.errorFingerprint === f))) return false;
        if (names.length === 0) return true;

        const lowerName = this.name.toLowerCase();
        return names.some(i => i.charAt(0) === '@'? lowerName === i.substring(1) : lowerName.includes(i));
    }

    get name() {
        return this.phaseRef?.name ?? this._name;
    }

    get commitId() {
        return this._sessionDetails.commitId;
    }

    get commitOrder() {
        return this._sessionDetails.commitOrder;
    }

    get streamId() {
        return this._sessionDetails.streamId;
    }

    get testDataId() {
        return this._sessionDetails.testDataId;
    }

    get testSession() {
        return this._sessionDetails.session;
    }

    get artifacts() {
        return this._sessionDetails.artifacts;
    }

    get testMetadata() {
        return this._sessionDetails.meta;
    }

    get test() {
        return this._sessionDetails.test;
    }
    get start() {
        return this.session?.start ?? this._start;
    }

    get duration() {
        return this.session?.duration ?? this._duration;
    }

    abstract fetchEventStream():  Promise<EventEntry[] | undefined>;

    devices: DeviceRef[];
    key: PhaseKey;
    outcome: TestPhaseOutcome;

    phaseRef?: TestPhaseRef;
    session?: PhaseSessionResult;
    componentRef?: any;
    hasWarning?: boolean;
    tags?: string[];
    errorFingerprint?: string;

    private _name: string;
    private _start: Date;
    private _duration: number;
    private _sessionDetails: TestSessionDetails;
}

export class TestSessionDetails {
    constructor(key: string, name: string, start: Date, duration: number, commitId: string, commitOrder: number, streamId: string, jobId: string, stepId: string) {
        this.key = key;
        this.name = name;
        this._start = start;
        this._duration = duration;
        this.commitId = commitId;
        this.commitOrder = commitOrder
        this.streamId = streamId;
        this.jobId = jobId;
        this.stepId = stepId;
        this.devices = new Map();
        this.phases = [];
        makeObservable(this);
    }

    get start() {
        return this.session?.start ?? this._start;
    }

    get duration() {
        return this.session?.duration ?? this._duration;
    }

    get artifacts(): ArtifactFactory | undefined {
        if (!this._artifactFactory && this.jobId && this.stepId) {
            this._artifactFactory = new ArtifactFactory(this.jobId, this.stepId);
        }
        return this._artifactFactory;
    }
    
    get phasesSucceededCount(): number {
        return this.session?.phasesSucceededCount ?? this._phasesSucceededCount;
    }
    set phasesSucceededCount(value: number) {
        this._phasesSucceededCount = value;
    }

    get phasesUnspecifiedCount(): number {
        return this.session?.phasesUnspecifiedCount ?? this._phasesUnspecifiedCount;
    }
    set phasesUnspecifiedCount(value: number) {
        this._phasesUnspecifiedCount = value;
    }

    get phasesFailedCount(): number {
        return this.session?.phasesFailedCount ?? this._phasesFailedCount;
    }
    set phasesFailedCount(value: number) {
        this._phasesFailedCount = value;
    }

    get outcome(): TestOutcome {
        return this.session?.outcome ?? this._outcome;
    }
    set outcome(value: TestOutcome) {
        this._outcome = value;
    }

    key: string;
    name: string;
    commitId: string;
    commitOrder: number;
    jobId: string;
    stepId: string;
    testDataId: string;
    streamId: string;
    devices: Map<string, DeviceRef>;
    phases: TestPhaseStatus[];
    
    test?: TestNameRef;
    meta?: MetadataRef;
    tags?: string[];
    preflightCommitId?: string;
    commandline?: string;

    get session(): TestSessionResult | undefined { return this._session; }

    @action
    setSession(value?: TestSessionResult) { this._session = value; }

    @observable
    private _session?: TestSessionResult;

    private _start: Date;
    private _duration: number;
    private _artifactFactory?: ArtifactFactory;
    private _phasesSucceededCount: number;
    private _phasesUnspecifiedCount: number;
    private _phasesFailedCount: number;
    private _outcome: TestOutcome;
}

export class TestNameRef {
    constructor(id: string, key: string, name: string, version: number) {
        this.id = id;
        this.key = key;
        this.name = name;
        this.version = version;
        this.lowerKey = this.key.toLowerCase();
        this.lowerName = this.name.toLowerCase();
    }

    isMatch(toMatch: string): boolean {
        return toMatch.charAt(0) === '@'? this.lowerName === toMatch.substring(1) || this.lowerKey === toMatch.substring(1) : this.lowerName.includes(toMatch) || this.lowerKey.includes(toMatch);
    }

    updateTags(tags: TestTagRef[]) {
        const newTags = new Set<TestTagRef>(tags);
        this.tagRefs = this.tagRefs? this.tagRefs.union(newTags) : newTags;
    }

    includesTags(toMatch: string[]): boolean {
        return toMatch.some(tag => this.tagRefs?.values().some(r => r.isMatch(tag)));
    }

    isMetaMatch(metaFilter: MetadataFilter): boolean {
        // match test metadata (not session metadata)
        for (const [key, values] of metaFilter.entries()) {
            const thisValue = this[key];
            if (!thisValue) {
                if (values.includes(NoMetaValue)) {
                    continue;
                }
                return false;
            }
            const toValidate = values.some((v) => v.indexOf('+') > -1) ? [thisValue.toLowerCase()] : thisValue.split('+').map((v) => v.toLowerCase());
            if (!toValidate.some((v) => values.includes(v))) {
                return false;
            }
        }
        return true;
    }

    updateRecipes(recipes: TestRecipeRef[]) {
        const newRecipes = new Set<TestRecipeRef>(recipes);
        this.recipeRefs = this.recipeRefs? this.recipeRefs.union(newRecipes) : newRecipes;
    }

    getRecipe(recipeId: TestRecipeId) {
        return this.recipeRefs?.keys().find(r => r.id === recipeId);
    }

    id: TestId;
    key: string;
    name: string;
    version: number;
    tagRefs?: Set<TestTagRef>;
    phases?: Map<PhaseKey, TestPhaseRef>;
    team?: string;
    harness?: string;
    profile?: string;
    intent?: string;
    recipeRefs?: Set<TestRecipeRef>;

    private lowerKey: string;
    private lowerName: string;
}

export class MetadataRef {

    constructor(id: string, entries: Metadata, version: number) {
        this.id =  id;
        this.version = version;
        this.entries = entries;
        this.orderedKeys = this.getKeys().sort((a, b) => {
            const indexa = MetadataRef.keysOrderPriority.indexOf(a);
            const indexb = MetadataRef.keysOrderPriority.indexOf(b);
            if (indexa === -1) return indexb === -1? a.localeCompare(b) : 1;
            if (indexb === -1) return -1;
            return indexa - indexb;
        });
        this.orderedValues = this.orderedKeys.map((k) => this.entries[k]!);
    }

    getKeys(): string[] {
        return Object.keys(this.entries);
    }

    getValues(): string[] {
        return this.orderedKeys.map((k) => this.entries[k]!).filter((v) => !MetadataRef.valuesToIgnore.has(v));
    }

    getValuesExcept(skipKeys: string[]): string[] {
        return this.orderedKeys.filter((k) => !skipKeys.includes(k)).map((k) => this.entries[k]!).filter((v) => !MetadataRef.valuesToIgnore.has(v));
    }

    getValue(key: string): string | undefined {
        return this.entries[key];
    }

    getCommonValues(commonKeys?: string[]): string[] | undefined {
        if (!commonKeys) {
            return undefined;
        }
        return this.orderedKeys.filter((k) => commonKeys.includes(k)).map((k) => this.entries[k]!).filter((v) => !MetadataRef.valuesToIgnore.has(v));
    }

    isMatch(metaFilter: MetadataFilter, extact?: boolean): boolean {
        if (extact && Object.keys(this.entries).length !== metaFilter.size) {
            return false;
        }
        for (const [key, values] of metaFilter.entries()) {
            const thisValue = this.entries[key];
            if (!thisValue) {
                // missing key
                return false;
            }
            const toValidate = values.some((v) => v.indexOf('+') > -1) ? [thisValue] : thisValue.split('+');
            if (!toValidate.some((v) => values.includes(v)) || (extact && values.length  !== toValidate.length)) {
                return false;
            }
        }
        return true;
    }

    affinityScale(ref: MetadataRef): number {
        return MetadataRef.identifyCommonKeys([this, ref]).length;
    }

    id: MetaId;
    version: number;
    entries: Metadata;
    orderedKeys: string[];
    orderedValues: string[];

    private static keysOrderPriority = ["Project", "Platform", "BuildTarget"]; // Should those be set from a config?
    private static valuesToIgnore = new Set(["default", "Default"]);

    static identifyCommonKeys(items: MetadataRef[]): string[] {
        if (!items.length) return [];
        const first = items[0].entries;
        const commonKeys = new Set(Object.keys(first));
        if (items.length > 1) {
            items.slice(1).forEach((item) => {
                commonKeys.values().forEach((key) => {
                    if (first[key] !== item.entries[key]) {
                        commonKeys.delete(key);
                    }
                });
            });
        }
        return Array.from(commonKeys);
    }
}

export class TestRecipeRef {
    constructor(id: string, streamId: string, jobTemplateId: string, jobStep: string, nodeClass: string, testVersion: string, timeoutMinutes: number, version: number) {
        this.id = id;
        this.streamId = streamId;
        this.jobTemplateId = jobTemplateId;
        this.jobStep = jobStep;
        this.nodeClass = nodeClass;
        this.testVersion = testVersion;
        this.timeoutMinutes = timeoutMinutes;
        this.version = version;
    }

    isMatch(recipeId: string) {
        return this.id === recipeId;
    }

    includeParams(paramKeys: string[]) {
        return paramKeys.some(key => this.params?.has(key));
    }

    isParamValueMatch(key: string, value: any) {
        return !!this.params && this.params.get(key) === value;
    }

    id: TestRecipeId;
    version: number;
    streamId: StreamId;
    jobTemplateId: string;
    jobStep: string;
    nodeClass: string;
    testVersion: string;
    timeoutMinutes: number;

    test?: TestNameRef;
    workflowId?: string;
    params?: Map<string, any>
}

export class TestAudit {
    constructor(testId: string, userId: string, userInputDate: Date, enableSchedule: boolean) {
        this.testId = testId;
        this.userId = userId;
        this.userInputDate = userInputDate;
        this.enableSchedule = enableSchedule;
    }

    clone(): TestAudit {
        return {
            ...this,
            owners: this.owners?.slice(),
            customers: this.customers?.slice(),
            notifications: this.notifications? new Map(this.notifications.entries()) : undefined,
            mutedNotificationStreams: this.mutedNotificationStreams ? new Set(this.mutedNotificationStreams) : undefined
        };
    }

    testId: TestId;
    userId: string;
    userInputDate: Date;
    enableSchedule: boolean;
    lastAuditDate?: Date;
    isUnderAudit?: boolean;
    owners?: string[];
    customers?: string[];
    notifications?: Map<StreamId, WorkflowId>;
    mutedNotificationStreams?: Set<StreamId>;
    team?: string;
    harness?: string;
    intent?: string;
    profile?: string;
    notes?: string;
}

export abstract class TestAuditRecords {
    constructor(test: TestNameRef) {
        this.history = [];
        this.test = test;
    }

    getLatest() {
        if (!this.history.length) {
            return;
        }

        return this.history[0];
    }

    appendRecord(audit: TestAudit) {
        this.history.push(audit);
    }

    sortRecords() {
        this.history.sort((a, b) => b.userInputDate.getTime() - a.userInputDate.getTime());
    }

    abstract post(entry: TestAudit): Promise<boolean>;

    test: TestNameRef;
    history: TestAudit[];
    // server message of the last failed post
    lastError?: string;
}

export class TestMetaStatus {
    constructor(test: TestNameRef) {
        this.sessions = new Map();
        this.test = test;
    }

    addSession(metaRef: MetadataRef, session: TestSessionResult) {
        if (!this.sessions.has(metaRef)) {
            this.sessions.set(metaRef, new TestSessionStatus(this.test));
        }

        this.sessions.get(metaRef)!.addSession(session);
    }

    getLastSession(metaRef: MetadataRef): TestSessionResult | undefined {
        return this.sessions.get(metaRef)?.getLastSession();
    }

    getPreviousSession(metaRef: MetadataRef, session: TestSessionResult): TestSessionResult | undefined {
        return this.sessions.get(metaRef)?.getPreviousSession(session);
    }

    addPhaseSession(metaRef: MetadataRef, phaseKey: PhaseKey, session: PhaseSessionResult) {
        if (!this.sessions.has(metaRef)) {
            this.sessions.set(metaRef, new TestSessionStatus(this.test));
        }

        this.sessions.get(metaRef)!.addPhaseSession(phaseKey, session);
    }

    getPhaseSessions(phaseKey: PhaseKey, metaRef?: MetadataRef): PhaseSessionResult[] | undefined {
        if (!metaRef) {
            return this.sessions.values().map(m => m.getPhaseSessions(phaseKey)).filter(m => m?.length).toArray().flat() as PhaseSessionResult[];
        }
        return this.sessions.get(metaRef)?.getPhaseSessions(phaseKey);
    }

    hasPhaseSession(phaseKey: PhaseKey, metaRef?: MetadataRef) {
        if (!metaRef) {
            return this.sessions.values().some((s) => !!s.phaseHistories.get(phaseKey));
        }
        return !!this.sessions.get(metaRef)?.phaseHistories.get(phaseKey);
    }

    resetPhaseHistories(metaRefs: MetadataRef[]) {
        metaRefs.forEach(metaRef => this.sessions.get(metaRef)?.resetPhaseHistories());
    }

    getMetadata(): MetadataRef[] {
        return this.sessions.keys().toArray();
    }

    includesMetadata(metaRef: MetadataRef): boolean {
        return this.sessions.has(metaRef);
    }

    includesAnyMetadata(metaRefs: Set<MetadataRef>): boolean {
        return metaRefs.keys().some((meta) => this.sessions.has(meta));
    }

    getMetadataLastSessions(metaFilter?: MetadataFilter): [MetadataRef, TestSessionResult][] {
        return this.sessions.entries().filter(([meta, status]) => status.history.length > 0 && (!metaFilter || meta.isMatch(metaFilter))).map(([meta, status]) => [meta, status.getLastSession()!] as [MetadataRef, TestSessionResult]).toArray();
    }

    // reset, and hand back the undo for a pass that fails, the status instances are kept either way
    takeSessions(): () => void {
        const previous = new Map<MetadataRef, TestSessionResult[]>();
        this.sessions.forEach((status, meta) => {
            previous.set(meta, status.history);
            status.resetHistory();
        });
        return () => {
            // drop the metadata the failed pass introduced, then put the histories back
            this.sessions.keys().filter(meta => !previous.has(meta)).toArray().forEach(meta => this.sessions.delete(meta));
            previous.forEach((history, meta) => this.sessions.get(meta)?.restoreHistory(history));
        };
    }

    sortSessions() {
        for (const status of this.sessions.values()) {
            status.sortSessions();
        }
    }

    sortPhaseSessions(phaseKey: PhaseKey) {
        for (const status of this.sessions.values()) {
            status.sortPhaseSessions(phaseKey);
        }
    }

    sessions: Map<MetadataRef, TestSessionStatus>;
    test: TestNameRef;
}

export class TestStatus {
    constructor() {
        this.tests = new Map();
    }

    addSession(testNameRef: TestNameRef, metaRef: MetadataRef, session: TestSessionResult) {
        if (!this.tests.has(testNameRef)) {
            this.tests.set(testNameRef, new TestMetaStatus(testNameRef));
        }

        this.tests.get(testNameRef)!.addSession(metaRef, session);
    }

    // reset the given tests, or all of them when omitted, and hand back the undo for a pass that fails
    takeSessions(tests?: TestNameRef[]): () => void {
        const filter = tests? new Set(tests) : undefined;
        const undo: (() => void)[] = [];
        const previous = new Set<TestNameRef>();
        this.tests.forEach((metaStatus, testRef) => {
            if (filter && !filter.has(testRef)) return;
            previous.add(testRef);
            undo.push(metaStatus.takeSessions());
        });
        return () => {
            // drop the tests the failed pass introduced, staying within the scope it was given
            this.tests.keys().filter(t => !previous.has(t) && (!filter || filter.has(t))).toArray().forEach(t => this.tests.delete(t));
            undo.forEach(restore => restore());
        };
    }

    getLastSession(testNameRef: TestNameRef, metaRef: MetadataRef): TestSessionResult | undefined {
        return this.tests.get(testNameRef)?.getLastSession(metaRef);
    }

    getPreviousSession(testNameRef: TestNameRef, metaRef: MetadataRef, session: TestSessionResult): TestSessionResult | undefined {
        return this.tests.get(testNameRef)?.getPreviousSession(metaRef, session);
    }

    addPhaseSession(testNameRef: TestNameRef, metaRef: MetadataRef, phaseKey: PhaseKey, session: PhaseSessionResult) {
        if (!this.tests.has(testNameRef)) {
            this.tests.set(testNameRef, new TestMetaStatus(testNameRef));
        }

        this.tests.get(testNameRef)!.addPhaseSession(metaRef, phaseKey, session);
    }

    getPhaseSessions(testNameRef: TestNameRef, phaseKey: PhaseKey, metaRef?: MetadataRef): PhaseSessionResult[] | undefined {
        return this.tests.get(testNameRef)?.getPhaseSessions(phaseKey, metaRef);
    }

    getMatchingTests(testNameRefs: Set<TestNameRef>, metaRefs: Set<MetadataRef>): TestNameRef[] {
        return this.tests.entries().filter(([test, status]) => testNameRefs.has(test) && status.includesAnyMetadata(metaRefs)).map(([test, status]) => test).toArray();
    }

    getTestNames(): TestNameRef[] {
        return this.tests.keys().toArray();
    }

    getTestNameMetadata(): [TestNameRef, TestMetaStatus][] {
        return this.tests.entries().toArray();
    }

    sortSessions() {
        for (const meta of this.tests.values()) {
            meta.sortSessions();
        }
    }

    tests: Map<TestNameRef, TestMetaStatus>;
}

export class TestStreamRef {

    constructor(streamId: string) {
        this.id = streamId;
        this.tests = [];
        this.meta = [];
        this.tags = [];

        this.testNames = new Set();
        this.metadataMap = new Map();
        this.tagNames = new Set();
        this.testmetaMap = new Map([
            ['team', new Set()],
            ['profile', new Set()],
            ['harness', new Set()]
        ]);
    }

    addTest(item: TestNameRef) {
        this.tests.push(item);
        this.testNames.add(item.name);
        this.indexTestMeta(item);
    }

    refreshTestMeta() {
        this.testmetaMap.forEach(values => values.clear());
        this.missingTestMetaKeys.clear();
        this.tests.forEach(test => this.indexTestMeta(test));
    }

    private indexTestMeta(item: TestNameRef) {
        if (item.team) {
            this.testmetaMap.get('team')!.add(item.team);
        }
        if (item.harness) {
            this.testmetaMap.get('harness')!.add(item.harness);
        }
        if (item.profile) {
            this.testmetaMap.get('profile')!.add(item.profile);
        }
        this.testmetaMap.keys().forEach(key => {
            if (!item[key]) {
                this.missingTestMetaKeys.add(key);
            }
        });
    }

    addMetadata(item: MetadataRef) {
        this.meta.push(item);
        item.getKeys().forEach((key) => {
            let meta = this.metadataMap.get(key);
            if (!meta) {
                meta = new Set<string>();
                this.metadataMap.set(key, meta!);
            }
            meta!.add(item.getValue(key)!);
        });
    }

    addTag(item: TestTagRef) {
        this.tags.push(item);
        this.tagNames.add(item.name);
    }

    getAllTestNames(): string[] {
        return  this.testNames.keys().toArray();
    }

    getAllMetadataKeys(): string[] {
        return  this.metadataMap.keys().toArray();
    }

    getAllMetadataValues(key: string): string[] | undefined {
        return this.metadataMap.get(key)?.keys().toArray();
    }

    getAllTestMetaKeys(): string[] {
        return this.testmetaMap.keys().toArray();
    }

    getAllTestMetaValues(key: string): string[] | undefined {
        return this.testmetaMap.get(key)?.keys().toArray();
    }

    hasTestsMissingMeta(key: string): boolean {
        return this.missingTestMetaKeys.has(key);
    }

    getAllTagNames(): string[] {
        return  this.tagNames.keys().toArray();
    }

    getMatchingTests(toMatchNames?: string[], toMatchTags?: string[], toMatchMeta?: MetadataFilter): Set<TestNameRef> {
        const lowerToMatchNames = toMatchNames?.map((i) => i.toLowerCase());
        const lowerToMatchTags = toMatchTags?.map((i) => i.toLowerCase());
        const lowerToMatchMeta = toMatchMeta? new Map(toMatchMeta.entries().map(([key, values]) => [key, values.map((v) => v.toLowerCase())])) : undefined;
        const matches: Set<TestNameRef> = new Set();
        this.tests.forEach((test) => {
            const isMatchNames = !lowerToMatchNames || lowerToMatchNames.some((key) => test.isMatch(key));
            const isMatchTags = !lowerToMatchTags || test.includesTags(lowerToMatchTags);
            const isMatchMeta = !lowerToMatchMeta || test.isMetaMatch(lowerToMatchMeta);
            if (isMatchNames && isMatchTags && isMatchMeta) {
                matches.add(test);
            }
        })

        return matches;
    }

    getMatchingMeta(toMatchMeta?: MetadataFilter): Set<MetadataRef> {
        const matches: Set<MetadataRef> = new Set();
        this.meta.forEach((meta) => {
            if (!toMatchMeta || meta.isMatch(toMatchMeta)) {
                matches.add(meta);
            }
        });

        return matches;
    }

    getMatchingTags(toMatchTags?: string[]): Set<TestTagRef> {
        const lowerToMatchTags = toMatchTags?.map((i) => i.toLowerCase());
        const matches: Set<TestTagRef> = new Set();
        this.tags.forEach((tag) => {
            if (!lowerToMatchTags || lowerToMatchTags.some((t) => tag.isMatch(t))) {
                matches.add(tag);
            }
        });

        return matches;
    }

    id: StreamId;
    tests: TestNameRef[];
    meta: MetadataRef[];
    tags: TestTagRef[];

    private testNames: Set<string>;
    private metadataMap: Map<string, Set<string>>;
    private tagNames: Set<string>;
    private testmetaMap: Map<string, Set<string>>;
    private missingTestMetaKeys: Set<string> = new Set();
}

export class TestDataFilterSearchParams {

    constructor(options?: any) {
        this.search =  new URLSearchParams(options);
    }

    private encodeKey(target: string, key?: string | null): string {
        if (!!key) {
            return `${target}.${key}`;
        }

        return target;
    }

    private encodeValue(items: string | string[]): string {
        if (!Array.isArray(items)) {
            return items;
        }

        return items.join('~');
    }

    private decodeKey(key: string): string[] {
        return key.split('.', 2);
    }

    private decodeValue(value: string): string[] {
        return value.split('~')
    }

    append(target: string, key: string | null, items: string | string[]) {
        const actual_key = this.encodeKey(target, key);
        const append_items = typeof items === "string"? [items] : items;
        const merged_items = new Set<string>(
            !this.search.has(actual_key)? append_items : [...this.decodeValue(this.search.get(actual_key)!), ...append_items]
        );

        this.search.set(actual_key, this.encodeValue(Array.from(merged_items)));
    }

    set(target: string, key: string | null, items?: string | string[]) {
        if (!items || !items.length) {
            this.delete(target, key);
            return;
        }

        this.search.set(this.encodeKey(target, key), this.encodeValue(items));
    }

    delete(target: string, key?: string | null, items?: string | string[]) {
        const actual_key = this.encodeKey(target, key);
        if (!this.search.has(actual_key)) {
            return;
        }
        if (!items) {
            this.search.delete(actual_key)
            return;
        }
        const current_items = new Set<string>(this.decodeValue(this.search.get(actual_key)!));
        const remove_items = new Set<string>(typeof items === "string"? [items] : items);
        this.search.set(actual_key, this.encodeValue(Array.from(current_items.difference(remove_items))));
    }

    get(target: string, key?: string | null): string[] | null {
        const actual_key = this.encodeKey(target, key);
        return this.search.has(actual_key)? this.decodeValue(this.search.get(actual_key)!) : null;
    }

    getGroup(target: string): Map<string, string[]> | null {
        const entries = new Map<string, string[]>();
        const targetKey = `${target}.`;

        this.search.keys().forEach(longKey => {
            if (longKey.startsWith(targetKey)) {
                entries.set(longKey.substring(targetKey.length), this.decodeValue(this.search.get(longKey)!));
            }
        });

        return entries;
    }

    deleteGroup(target: string) {
        const targetKey = `${target}.`;

        this.search.keys().forEach(longKey => {
            if (longKey.startsWith(targetKey)) {
                this.search.delete(longKey);
            }
        });
    }

    has(target: string, key?: string | null, items?: string | string[]): boolean {
        const actual_key = this.encodeKey(target, key);
        if (!!items) {
            if (!this.search.has(actual_key)) {
                return false;
            }
            const current_items = new Set<string>(this.decodeValue(this.search.get(actual_key)!));
            return typeof items === "string"? current_items.has(items) : items.every((item) => current_items.has(item));
        } else {
            return this.search.has(actual_key);
        }
    }

    toString(): string {
        return this.search.toString();
    }

    private search: URLSearchParams;
}

export class TestDataHandler {

    constructor() {
        TestDataHandler.instance = this;
        makeObservable(this);
        // setup reactions to debounce the search and filter refresh
        reaction(
            () => this.filterUpdated,
            () => this.updateFilter(),
            { delay: filterRefreshMS }
        );
        reaction(
            () => this.checkSearchUpdated,
            () => this.onSearchUpdated(),
            { delay: 100 }
        );
    }

    async initialize(search: string, searchCallback?: (search: string, replace?: boolean) => void) {
        const original = search;
        search = this.applySavedFilter(search);
        this.filterState = this.filterFromSearch(search);
        if (this.normalizeIssuesParam()) this.queueHistoryReplace();
        this.searchCallback = searchCallback;
        this.filterRestored = search !== original;
        if (this.filterRestored) {
            this.queueHistoryReplace();
        }
        this.checkSearchCallback(original);
        await this.load();
    }

    clear() {
        this.searchCallback = undefined;
        this.filterState = {};
        this.search = new TestDataFilterSearchParams();
        this.testStreams = new Map();
        this.commitIdDates = new Map();
        this.testStatus = new Map();
        this.fullyQueriedStreams = new Set();
        this.partialTestSessions = new Set();
        this.pendingTestSessions = new Map();
        this.pendingCommitBackfills = new Map();
        this.loaded = false;
        this.streamQueryDeferred = false;
    }

    syncSearchParam(search: string) {
        if (search != this.search.toString()) {
            const prevFilterState = testDataStateToString(this.filterState);
            this.filterState = this.filterFromSearch(search);
            if (this.normalizeIssuesParam()) {
                this.queueHistoryReplace();
                this.checkSearchCallback(search);
            }
            if (prevFilterState !== testDataStateToString(this.filterState)) {
                this.setFilterUpdated();
            }
            this.setSearchUpdated();
        }
        if (this.streamQueryDeferred && !hasSessionDeepLink(this.search)) {
            this.queryStreamUnlessDeferred(this.filterState.stream);
        }
    }

    private normalizeIssuesParam(): boolean {
        const first = (value: string | string[] | null | undefined) => Array.isArray(value) ? value[0] : value ?? undefined;
        const { issues, changed } = resolveIssuesParam(first(this.getSearchParam('issues')), first(this.getSearchParam('grid')));
        if (changed) {
            if (issues !== undefined) {
                this.search.set('issues', null, issues);
            } else {
                this.search.delete('issues');
            }
        }
        return changed;
    }

    private checkSearchCallback(previous: string): boolean {
        if (previous != this.search.toString()) {
            this.setCheckSearchUpdated();
            return true;
        }
        return false;
    }

    setSearchParam(key: string, value: string | string[], replace?: boolean) {
        const previous = this.search.toString();
        this.search.set(key, null, value);
        this.checkSearchCallback(previous) && replace && this.queueHistoryReplace();
    }

    removeSearchParam(key: string, replace?: boolean) {
        const previous = this.search.toString();
        this.search.delete(key);
        this.checkSearchCallback(previous) && replace && this.queueHistoryReplace();
    }

    getSearchParam(key: string): string | string[] | null | undefined {
        const values = this.search.get(key);
        if (values?.length === 1) return values[0];
        return values;
    }

    setQueryWeeks(weeks: number) {
        if (weeks !== this.filterState.weeks) {
            this.filterState.weeks = weeks;
            if (weeks && weeks > defaultQueryWeeks) {
                // scrap the cache
                this.testStatus = new Map();
                this.fullyQueriedStreams = new Set();
                this.partialTestSessions = new Set();
                this.pendingTestSessions = new Map();
                this.pendingCommitBackfills = new Map();
            }
            this.setFilterUpdated();
        }
    }

    addMetadata(key: string, value: string) {

        const state = this.filterState;
        const meta = state.metadata?.get(key);

        if (!!meta && meta!.includes(value)) {
            return;
        }

        if (!state.metadata) {
            state.metadata = new Map();
        }

        if (!meta) {
            state.metadata!.set(key, [value]);
        } else {
            state.metadata!.get(key)!.push(value);
        }

        this.setFilterUpdated();
    }

    removeMetadata(key: string, value?: string) {

        const state = this.filterState;
        const meta = state.metadata?.get(key);
        if (!!value) {
            const idx = meta?.indexOf(value!);

            if (!meta || !isNumber(idx) || idx! < 0) {
                return;
            }

            meta!.splice(idx!, 1);
        }

        if (!value || !meta!.length) {
            state.metadata!.delete(key);
        }

        this.setFilterUpdated();
    }

    addTestMeta(key: string, value: string) {

        const state = this.filterState;
        const meta = state.testmeta?.get(key);

        if (!!meta && meta!.includes(value)) {
            return;
        }

        if (!state.testmeta) {
            state.testmeta = new Map();
        }

        if (!meta) {
            state.testmeta!.set(key, [value]);
        } else {
            state.testmeta!.get(key)!.push(value);
        }

        this.setFilterUpdated();
    }

    removeTestMeta(key: string, value?: string) {

        const state = this.filterState;
        const meta = state.testmeta?.get(key);
        if (!!value) {
            const idx = meta?.indexOf(value!);

            if (!meta || !isNumber(idx) || idx! < 0) {
                return;
            }

            meta!.splice(idx!, 1);
        }

        if (!value || !meta!.length) {
            state.testmeta!.delete(key);
        }

        this.setFilterUpdated();
    }

    addTest(test: string) {

        const state = this.filterState;

        if (state.tests) {
            if (state.tests.includes(test)) {
                return;
            }
        }

        if (!state.tests) {
            state.tests = [];
        }

        state.tests.push(test);

        this.setFilterUpdated();
    }

    removeTest(test: string) {

        const state = this.filterState;

        const idx = state.tests?.indexOf(test);
        if (!isNumber(idx) || idx! < 0) {
            return;
        }

        state.tests!.splice(idx!, 1);

        if (!state.tests!.length) {
            state.tests = undefined;
        }

        this.setFilterUpdated();
    }

    addTag(tag: string) {

        const state = this.filterState;

        if (state.tags) {
            if (state.tags.includes(tag)) {
                return;
            }
        }

        if (!state.tags) {
            state.tags = [];
        }

        state.tags.push(tag);

        this.setFilterUpdated();
    }

    removeTag(tag: string) {

        const state = this.filterState;

        const idx = state.tags?.indexOf(tag);
        if (!isNumber(idx) || idx! < 0) {
            return;
        }

        state.tags!.splice(idx!, 1);

        if (!state.tags!.length) {
            state.tags = undefined;
        }

        this.setFilterUpdated();
    }

    selectStream(streamId?: StreamId) {

        const state = this.filterState;

        if (state.stream === streamId) {
            return;
        }

        state.stream = streamId;

        this.setFilterUpdated();
    }

    /// All test names from current stream
    get allStreamTestNames(): string[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef.getAllTestNames().sort((a, b) => a.localeCompare(b));
    }

    /// All test tags from current stream
    get allStreamTestTags(): string[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef.getAllTagNames().sort((a, b) => a.localeCompare(b));
    }

    /// All metadata keys from current stream
    get allStreamMetadataKeys(): string[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef.getAllMetadataKeys().sort((a, b) => a.localeCompare(b));
    }

    /// All metadata values for a key from current stream
    getAllStreamMetadataValues(key: string): string[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef.getAllMetadataValues(key)?.sort((a, b) => a.localeCompare(b)) ?? [];
    }

    /// All test metadata keys from current stream
    get allStreamTestMetaKeys(): string[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef.getAllTestMetaKeys().sort((a, b) => a.localeCompare(b));
    }

    /// Current stream has tests without this test meta key
    streamHasTestsMissingMeta(key: string): boolean {
        const state = this.filterState;
        return !!state.stream && !!this.testStreams.get(state.stream)?.hasTestsMissingMeta(key);
    }

    /// All test metadata values for a key from current stream
    getAllStreamTestMetaValues(key: string): string[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef.getAllTestMetaValues(key)?.sort((a, b) => a.localeCompare(b)) ?? [];
    }

    /// Lowercase teams with no results in current stream
    get streamTeamsWithoutResults(): Set<string> {

        const state = this.filterState;
        const testStreamRef = state.stream ? this.testStreams.get(state.stream) : undefined;
        if (!testStreamRef) {
            return new Set();
        }

        // assume results until the stream status is loaded
        const status = this.testStatus.get(state.stream!);
        if (!status || this.queryLoading || this.subQueryLoading || this.testDataQueryLoading) {
            return new Set();
        }

        const tested = status.tests;
        const teams = new Set<string>();
        const withResults = new Set<string>();
        for (const test of testStreamRef.tests) {
            if (!test.team) {
                continue;
            }
            const team = test.team.toLowerCase();
            teams.add(team);
            if (tested?.has(test)) {
                withResults.add(team);
            }
        }
        return teams.difference(withResults);
    }

    /// Tests that match current filters
    get filteredTests(): TestNameRef[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        const testStatus = this.testStatus.get(state.stream);
        if (!testStatus) {
            return [];
        }

        const metaRefs = testStreamRef!.getMatchingMeta(state.metadata);
        const testNameRefs = testStreamRef!.getMatchingTests(state.tests, state.tags, state.testmeta);

        return testStatus!.getMatchingTests(testNameRefs, metaRefs).sort((a, b) => a.name.localeCompare(b.name));
    }

    /// Filtered tests with a team but no results
    get filteredTestsWithoutResults(): TestNameRef[] {

        const state = this.filterState;
        const testStreamRef = state.stream ? this.testStreams.get(state.stream) : undefined;
        if (!testStreamRef) {
            return [];
        }

        // tests with results on other metadata are not missing
        const tested = this.testStatus.get(state.stream!)?.tests;
        const testNameRefs = testStreamRef.getMatchingTests(state.tests, state.tags, state.testmeta);
        return testNameRefs.keys().filter(t => !!t.team && !tested?.has(t)).toArray().sort((a, b) => a.name.localeCompare(b.name));
    }

    /// Metadata that match current filters
    get filteredMetadata(): MetadataRef[] {

        const state = this.filterState;
        if (!state.stream) {
            return [];
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return [];
        }

        return testStreamRef!.getMatchingMeta(state.metadata).keys().toArray().sort((a, b) => a.orderedValues.join().localeCompare(b.orderedValues.join()));
    }

    /// Tags that match current tag filters, return undefined if no tag is selected
    get selectedTags(): TestTagRef[] | undefined {

        const state = this.filterState;
        if (!state.stream) {
            return undefined;
        }

        const testStreamRef = this.testStreams.get(state.stream);
        if (!testStreamRef) {
            return undefined;
        }

        if (!state.tags) {
            return undefined;
        }

        const lowerTags = state.tags.map(t => t.toLowerCase());
        return testStreamRef!.getMatchingTags(lowerTags).keys().toArray().sort((a, b) => a.name.localeCompare(b.name));
    }

    findTestById(testId: string): TestNameRef | undefined {
        for (const testStream of this.testStreams.values()) {
            const test = testStream.tests.find(t => t.id === testId);
            if (test) return test;
        }
        return undefined;
    }

    getStreamsWithTest(test: TestNameRef): StreamId[] {
        return this.testStreams.entries()
                    .filter(([, testStream]) => testStream.tests.some(t => t === test))
                    .map(([streamId, ]) => streamId).toArray();
    }

    /// Streams with tests matching any of the teams, all streams when no team is given
    getStreamsWithTeams(teams?: string[]): StreamId[] {
        if (!teams?.length) {
            return this.availableStreams;
        }
        const filter: MetadataFilter = new Map([["team", teams]]);
        return this.testStreams.entries()
                    .filter(([, testStream]) => testStream.getMatchingTests(undefined, undefined, filter).size > 0)
                    .map(([streamId, ]) => streamId).toArray();
    }

    private queryStreamUnlessDeferred(streamId?: StreamId) {
        if (hasSessionDeepLink(this.search)) {
            this.streamQueryDeferred = true;
            return;
        }
        this.streamQueryDeferred = false;
        this.query(streamId);
    }

    private queueHistoryReplace() {
        this.nextHistoryReplace = true;
    }

    private popHistoryReplace(): boolean | undefined {
        const replace = this.nextHistoryReplace;
        this.nextHistoryReplace = undefined;
        return replace;
    }

    private updateFilter() {
        if (this.checkUpdateFilter()) {
            this.onSearchUpdated();
        }
        // not before load, clear() resets the state
        if (this.loaded) {
            userStorage.setItem(StoreKey.HubFilterState, this.filterState);
        }
    }

    // seed the filters from user storage unless the url already carries some
    private applySavedFilter(search: string): string {
        const params = new TestDataFilterSearchParams(search);
        const hasFilter = ["stream", "tests", "tags", "weeks"].some(k => params.has(k)) || params.getGroup("meta")!.size > 0 || params.getGroup("tmeta")!.size > 0;
        const saved = userStorage.getItem(StoreKey.HubFilterState);
        // a deep link names its own context
        const hasDeepLink = ["session", "grid", "job", "step"].some(k => params.has(k));
        if (hasFilter || hasDeepLink || !saved) {
            return search;
        }
        try {
            saved.weeks && params.set("weeks", null, saved.weeks.toString());
            params.set("stream", null, saved.stream);
            params.set("tests", null, saved.tests);
            params.set("tags", null, saved.tags);
            saved.metadata?.forEach((values, key) => params.set("meta", key, values));
            saved.testmeta?.forEach((values, key) => params.set("tmeta", key, values));
            return params.toString();
        } catch (reason) {
            // malformed saved state must never block the hub from opening
            console.error(reason);
            userStorage.setItem(StoreKey.HubFilterState, undefined);
            return search;
        }
    }

    private onSearchUpdated() {
        this.setSearchUpdated();
        if (this.searchCallback) {
            this.searchCallback(this.search.toString(), this.popHistoryReplace());
        }
    }

    private checkUpdateFilter(): boolean {
        const state = this.filterState;
        state.weeks = state.weeks ? state.weeks : undefined;
        state.stream = state.stream ? state.stream : undefined;
        state.metadata = state.metadata && state.metadata.size > 0 ? state.metadata : undefined;
        state.testmeta = state.testmeta && state.testmeta.size > 0 ? state.testmeta : undefined;
        state.tests = state.tests?.sort((a, b) => a.localeCompare(b));
        state.tags = state.tags?.sort((a, b) => a.localeCompare(b));

        let needUpdate = false;
        const search = this.search;

        needUpdate = needUpdate || search.get('weeks')?.[0] !== state.weeks?.toString();
        if (needUpdate) {
            search.set("weeks", null, state.weeks?.toString());
        }

        needUpdate = needUpdate || search.get('stream')?.[0] !== state.stream;
        if (needUpdate) {
            search.set("stream", null, state.stream);
        }

        needUpdate = needUpdate || search.get('tests')?.toString() !== state.tests?.toString();
        if (needUpdate) {
            search.set("tests", null, state.tests);
        }

        needUpdate = needUpdate || search.get('tags')?.toString() !== state.tags?.toString();
        if (needUpdate) {
            search.set("tags", null, state.tags);
        }

        const metaKeys = new Set<string>(search.getGroup("meta")?.keys());
        metaKeys.union(new Set(state.metadata?.keys())).keys().forEach(key => {
            needUpdate = needUpdate || search.get('meta', key)?.toString() !== state.metadata?.get(key)?.toString();
            search.set("meta", key, state.metadata?.get(key));
        });

        const testMetaKeys = new Set<string>(search.getGroup("tmeta")?.keys());
        testMetaKeys.union(new Set(state.testmeta?.keys())).keys().forEach(key => {
            needUpdate = needUpdate || search.get('tmeta', key)?.toString() !== state.testmeta?.get(key)?.toString();
            search.set("tmeta", key, state.testmeta?.get(key));
        });

        if (needUpdate) {
            this.queryStreamUnlessDeferred(state.stream);
            return true;
        }

        return false;
    }

    private filterFromSearch(searchInfo: string): TestDataState {
        const search = new TestDataFilterSearchParams(searchInfo);
        this.search = search;

        const state: TestDataState = {};

        const stream = search.get("stream") ?? undefined;
        const metadata = search.getGroup("meta");
        const testmeta = search.getGroup("tmeta");
        const tests = search.get("tests") ?? undefined;
        const tags = search.get("tags") ?? undefined;
        const weeks = search.get("weeks") ?? undefined;

        state.stream = stream && stream.length > 0? stream[0] : undefined;
        state.metadata = metadata && metadata.size > 0 ? metadata : undefined;
        state.testmeta = testmeta && testmeta.size > 0 ? testmeta : undefined;
        state.tests = tests;
        state.tags = tags;
        state.weeks = weeks && weeks.length > 0 ? parseInt(weeks[0]) : defaultQueryWeeks;
        if (typeof (state.weeks) !== "number") {
            state.weeks = defaultQueryWeeks;
        }

        return state;
    }

    private aggregateCommitDates = (session: TestSessionResult) => {
        /// Update uniform commit dates
        const date = this.commitIdDates.get(session.commitId);
        const rdate = session.start;
        // unset (epoch/invalid) start dates must not win as the earliest, but an entry must always exist (graphs assume it)
        const bValid = rdate.getTime() > 0;
        // Use the earliest date for summary, otherwise gets confusing when a CL spans days
        if (!date || (bValid && (!(date.getTime() > 0) || date.getTime() > rdate.getTime()))) {
            this.commitIdDates.set(session.commitId, rdate);
        }
    }

    private get sessionQueryWeeks() {
        const state = this.filterState;
        return state.weeks && state.weeks > defaultQueryWeeks ? state.weeks : defaultQueryWeeks;
    }

    // serial queue, session writers must not overlap. the loading flags are observed, they gate nothing
    private sessionQueryLock: Promise<unknown> = Promise.resolve();

    // no reentrancy, `work` must not call another session writer
    private withSessionQueries<T>(work: () => Promise<T>): Promise<T> {
        const run = this.sessionQueryLock.then(work);
        // a rejected writer must not poison the queue
        this.sessionQueryLock = run.catch(() => {});
        return run;
    }

    // false when any version failed, the caller must not treat the pass as complete
    private async fetchSessions(testStreamRef: TestStreamRef, testStatus: TestStatus, tests?: TestNameRef[], maxSessionsPerTest?: number) {
        const queryWeeks = this.sessionQueryWeeks;
        let fetched = true;
        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.debug(`Fetching from version ${fetcherVersion.version} test sessions${!tests? "" : ` of ${tests.map(t => t.name).join(', ')}`}`);
            try {
                await fetcherVersion.fetchTestSessions(testStreamRef, testStatus, queryWeeks, this.aggregateCommitDates, tests, maxSessionsPerTest);
            } catch (reason) {
                /** ignore failed attempt to try with next version */
                console.debug(`Failed to fetch sessions from version ${fetcherVersion.version}: ${reason}`);
                fetched = false;
            }
        }
        return fetched;
    }

    async query(streamId?: StreamId, isSubQuery: boolean = false) {

        return this.withSessionQueries(async () => {

            // not testStatus, a stream may hold a single test and still need the full pass
            if (!streamId || !this.testStreams.has(streamId) || this.fullyQueriedStreams.has(streamId)) {
                isSubQuery? this.setSubQueryLoading(false): this.setQueryLoading(false);
                return;
            }

            const testStreamRef: TestStreamRef = this.testStreams.get(streamId)!;
            let testStatus = this.testStatus.get(streamId);
            if (!testStatus) {
                testStatus = new TestStatus();
                this.testStatus.set(streamId, testStatus);
            }

            // a test already marked complete (full, uncapped history from a prior per-test
            // fetch) must be left untouched by this capped pass — resetting and refetching it
            // here would truncate data we already have in full.
            const coveredTests = new Set(testStreamRef.tests.filter(t => this.partialTestSessions.has(`${streamId}/${t.id}`)));
            const testsToFetch = coveredTests.size? testStreamRef.tests.filter(t => !coveredTests.has(t)) : undefined;

            if (testsToFetch?.length === 0) {
                // every test already has complete data, nothing lacking to fetch for this stream
                this.fullyQueriedStreams.add(streamId);
                isSubQuery? this.setSubQueryLoading(false): this.setQueryLoading(false);
                return;
            }

            isSubQuery? this.setSubQueryLoading(true): this.setQueryLoading(true);

            // clear history for the tests this pass is about to (re)fetch, instances are kept
            const restoreSessions = testStatus.takeSessions(testsToFetch);

            this.fullyQueriedStreams.add(streamId);

            if (!await this.fetchSessions(testStreamRef, testStatus, testsToFetch, defaultMaxTestSessionsPerTest)) {
                // an incomplete pass must not empty the view, leave the stream uncached so the next one retries
                restoreSessions();
                this.fullyQueriedStreams.delete(streamId);
            } else {
                /// sort session history by commit order descending
                testStatus.sortSessions();
                // this pass is capped, so fullyQueriedStreams no longer guarantees every test's
                // history is complete. Only mark a test as covered (skippable by
                // queryTestSessions) if none of its metas actually hit the cap.
                (testsToFetch ?? testStreamRef.tests).forEach(test => {
                    const capped = testStatus.tests.get(test)?.sessions.values().some(status => status.history.length >= defaultMaxTestSessionsPerTest);
                    if (!capped) {
                        this.partialTestSessions.add(`${streamId}/${test.id}`);
                    }
                });
            }

            if (this.loaded) {
                isSubQuery? this.setSubQueryLoading(false): this.setQueryLoading(false);
                !isSubQuery && this.setSearchUpdated();
            }
        });
    }

    // join an in-flight fetch keyed by streamId/testId rather than queue behind it, or start one; concurrent callers share one request
    private joinOrFetchSessions(pendingMap: Map<string, Promise<void>>, key: string, work: () => Promise<void>): Promise<void> {
        let fetching = pendingMap.get(key);
        if (!fetching) {
            fetching = this.withSessionQueries(work).finally(() => { pendingMap.delete(key); });
            pendingMap.set(key, fetching);
        }
        return fetching;
    }

    // load one test's sessions without pulling every test of the stream
    async queryTestSessions(test: TestNameRef, streamId: StreamId, isSubQuery: boolean = false) {

        if (!this.testStreams.has(streamId)) return;

        const partialKey = `${streamId}/${test.id}`;

        return this.joinOrFetchSessions(this.pendingTestSessions, partialKey, async () => {
            const testStreamRef = this.testStreams.get(streamId);
            // already covered (query() only marks a test here if it wasn't capped), or an
            // unknown test that would match nothing. fullyQueriedStreams alone is not enough
            // since query() is capped.
            if (!testStreamRef
                || this.partialTestSessions.has(partialKey)
                || !testStreamRef.tests.some(t => t === test)) {
                return;
            }

            isSubQuery? this.setSubQueryLoading(true): this.setQueryLoading(true);
            try {
                let testStatus = this.testStatus.get(streamId);
                if (!testStatus) {
                    testStatus = new TestStatus();
                    this.testStatus.set(streamId, testStatus);
                }

                // a previous failed pass may have left some of it in, so this cannot just append
                const restoreSessions = testStatus.takeSessions([test]);

                if (!await this.fetchSessions(testStreamRef, testStatus, [test])) {
                    // leave the test uncached so the next caller retries
                    restoreSessions();
                } else {
                    testStatus.tests.get(test)?.sortSessions();
                    this.partialTestSessions.add(partialKey);
                }
            } finally {
                isSubQuery? this.setSubQueryLoading(false): this.setQueryLoading(false);
            }
        });
    }

    // in place, keeping the TestMetaStatus instance views hold as a prop
    async refreshTestSessions(test: TestNameRef, streamId?: StreamId) {

        const id = streamId ?? this.filterState.stream;
        if (!id) return;

        // a full query resets the history this adds to, so take the queue
        return this.withSessionQueries(async () => {

            const testStreamRef = this.testStreams.get(id);
            const testStatus = this.testStatus.get(id);
            const metaStatus = testStatus?.tests.get(test);
            if (!testStreamRef || !testStatus || !metaStatus) return;

            // no loading flag, the caller owns the refresh state for its own view
            const sessionsCounts = new Map(metaStatus.sessions.entries().map(([meta, status]) => [meta, status.history.length]));

            // polling for whether the test ran again, only the latest per meta is needed
            await this.fetchSessions(testStreamRef, testStatus, [test], 1);

            const updatedMeta = metaStatus.sessions.entries()
                .filter(([meta, status]) => status.history.length !== (sessionsCounts.get(meta) ?? 0))
                .map(([meta,]) => meta).toArray();
            if (!updatedMeta.length) return;

            metaStatus.sortSessions();
            metaStatus.resetPhaseHistories(updatedMeta);
        });
    }

    // force a refetch of this test's sessions, bypassing the partialTestSessions cache, to backfill commitIdDates for these phase sessions
    async backfillCommitDates(test: TestNameRef, streamId: StreamId, phaseSessions: PhaseSessionResult[]): Promise<boolean> {
        if (!phaseSessions.some(s => !this.commitIdDates.has(s.commitId))) return false;

        const key = `${streamId}/${test.id}`;
        await this.joinOrFetchSessions(this.pendingCommitBackfills, key, async () => {
            const testStreamRef = this.testStreams.get(streamId);
            const testStatus = this.testStatus.get(streamId);
            if (!testStreamRef || !testStatus) return;

            try {
                await this.fetchSessions(testStreamRef, testStatus, [test], defaultMaxTestSessionsPerTest);
                testStatus.tests.get(test)?.sortSessions();
            } catch (reason) {
                console.debug(`Failed to backfill commit dates for ${test.name}: ${reason}`);
            }
        });

        // every caller re-checks its own sessions against the shared fetch's result, since a
        // joining caller's sessions are not necessarily the ones the initiator was missing
        return phaseSessions.some(s => this.commitIdDates.has(s.commitId));
    }

    async queryTestData(testDataId: string, isInBatch?: boolean): Promise<TestSessionDetails | undefined> {
        if (this.testTestData.has(testDataId)) {
            if (!isInBatch) this.setTestDataQueryLoading(false);
            return this.testTestData.get(testDataId);
        }

        this.setTestDataQueryLoading(true);

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.debug(`Fetching from version ${fetcherVersion.version} test data`)
            try {
                const sessionDetails = await fetcherVersion.fetchTestData(testDataId);
                if (sessionDetails) {
                    this.testTestData.set(testDataId, sessionDetails)
                    // only this test's sessions are needed here
                    this.queryTestSessions(sessionDetails.test!, sessionDetails.streamId, !!this.stream && sessionDetails.streamId !== this.stream).then(() => {
                        const session = this.getStatusStream(sessionDetails.streamId)?.tests.get(sessionDetails.test!)?.sessions.get(sessionDetails.meta!)?.history.find(s => s.testDataId === testDataId);
                        sessionDetails.setSession(session);
                    });
                    /// stop fetching if a valid object was pulled
                    break;
                }
            }  catch(reason) {
                /** ignore failed attempt to try with next version */
                console.debug(`Failed to fetch from version ${fetcherVersion.version}: ${reason}`);
            }
        }

        if (this.loaded && !isInBatch) {
            this.setTestDataQueryLoading(false);
        }

        return this.testTestData.get(testDataId);
    }

    async queryJobStepTestData(jobId: string, stepId: string): Promise<JobStepTestDataItem[] | undefined> {
        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.debug(`Fetching from version ${fetcherVersion.version} job step test data`)
            try {
                const response = await fetcherVersion.fetchJobStepTestData(jobId, stepId);
                if (response) {
                    return response
                }
            }  catch(reason) {
                /** ignore failed attempt to try with next version */
                console.debug(`Failed to fetch from version ${fetcherVersion.version}: ${reason}`);
            }
        }
    }

    async queryPhaseSessions(phases: TestPhaseStatus[], streamId: StreamId, isSubQuery: boolean = false) {

        if (phases.length === 0) {
            return;
        }

        const test = phases[0].test!;
        if (!phases.every(phase => phase.test === test)) {
            console.error('Phase sessions query is not for the same test');
            return;
        }

        let testStatus = this.testStatus.get(streamId)?.tests.get(test);
        const phaseKeys = Array.from(new Set(phases.map(phase => phase.key)));

        const associatePhaseSessions = () => {
            const status = testStatus;
            if (status) {
                const sessionsByTestDataId = new Map<string, TestSessionResult>();
                phases.forEach(phase => {
                    if (!phase.session) {
                        let testSessionId = phase.testSession?.id;
                        if (!testSessionId && phase.testMetadata && phase.testDataId) {
                            // testSession may still be racing in the background, fall back to a testDataId lookup
                            testSessionId = sessionsByTestDataId.get(phase.testDataId)?.id;
                            if (!testSessionId) {
                                const session = status.sessions.get(phase.testMetadata)?.history.find(h => h.testDataId === phase.testDataId);
                                if (!!session) {
                                    sessionsByTestDataId.set(session.testDataId!, session);
                                    testSessionId = session.id;
                                }
                            }
                        }
                        /// associate the corresponding phase session with the phase status
                        phase.associateSession(status.getPhaseSessions(phase.key, phase.testMetadata), testSessionId);
                        /// associate the corresponding phase reference
                        phase.phaseRef = test.phases?.get(phase.key);
                    }
                });
            }
        }

        // Try resolving from already-cached data first
        associatePhaseSessions();
        // Check if all phases already have sessions
        if (testStatus && phases.every(phase => !!phase.session)) {
            isSubQuery? this.setSubPhaseQueryLoading(false): this.setPhaseQueryLoading(false);
            return;
        }

        isSubQuery? this.setSubPhaseQueryLoading(true): this.setPhaseQueryLoading(true);

        await this.queryTestSessions(test, streamId, isSubQuery);
        testStatus = this.testStatus.get(streamId)?.tests.get(test);
        if (!testStatus) {
            isSubQuery? this.setSubPhaseQueryLoading(false): this.setPhaseQueryLoading(false);
            return;
        }

        const queryWeeks = this.sessionQueryWeeks;

        const testStreamRef = this.testStreams.get(streamId)!;

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            /// fetch only from the matching version
            if (fetcherVersion.version === test.version) {
                console.debug(`Fetching from version ${fetcherVersion.version} test phase sessions`);
                try {
                    await fetcherVersion.fetchPhaseSessions(testStreamRef, testStatus, phaseKeys, queryWeeks);
                } catch (reason) {
                    /** ignore failure as getting the related phase sessions is optional to display content */
                    console.debug(`Failed to fetch from version ${fetcherVersion.version}: ${reason}`);
                }
                break;
            }
        }

        /// sort phase session history by commit order descending for all phases
        phaseKeys.forEach(phaseKey => {
            testStatus.sortPhaseSessions(phaseKey);
        });

        associatePhaseSessions();

        if (this.loaded) {
            isSubQuery? this.setSubPhaseQueryLoading(false): this.setPhaseQueryLoading(false);
        }
    }

    async queryTestPhases(test: TestMetaStatus, phaseKeys?: string[]) {

        if (!!phaseKeys && phaseKeys.every(phaseKey => test.test.phases?.get(phaseKey))) {
            this.setPhaseQueryLoading(false);
            return;
        }

        this.setPhaseQueryLoading(true);

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            /// fetch only from the matching version
            console.debug(`Fetching from version ${fetcherVersion.version} test phases`);
            try {
                await fetcherVersion.fetchTestPhases(test, phaseKeys);
                break;
            } catch (reason) {
                /** ignore failed attempt to try with next version */
                console.debug(`Failed to fetch phases from version ${fetcherVersion.version}: ${reason}`);
            }
        }

        this.setPhaseQueryLoading(false)
    }

    async queryRecipes(test: TestNameRef, recipeIds: TestRecipeId[]) {

        const missingRecipes = recipeIds.filter(r => !test.getRecipe(r));
        if (missingRecipes.length === 0) {
            this.setRecipeQueryLoading(false);
            return;
        }

        this.setRecipeQueryLoading(true);

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            /// fetch only from the matching version
            if (fetcherVersion.version === test.version) {
                console.debug(`Fetching from version ${fetcherVersion.version} test recipes`);
                try {
                    await fetcherVersion.fetchTestRecipes(test, missingRecipes);
                } catch (reason) {
                    console.debug(`Failed to fetch recipes from version ${fetcherVersion.version}: ${reason}`);
                }
                break;
            }
        }

        if (this.loaded) {
            this.setRecipeQueryLoading(false);
        }
    }

    // fetchTestAudit stores an empty record before its request resolves, so presence in testAudits does not mean loaded
    // withHistory marks entries that fetch history; a history query must not rely on a latest-only entry
    private auditsInFlight = new Map<TestNameRef, { request: Promise<void>, withHistory: boolean }>();

    async queryAudits(tests: TestNameRef[], withHistory?: boolean, quiet?: boolean) {

        const getInFlight = () => {
            const requests = new Set<Promise<void>>();
            tests.forEach(t => {
                const entry = this.auditsInFlight.get(t);
                entry && requests.add(entry.request);
            });
            return requests;
        };

        const getMissing = () => tests.filter(t => {
            const entry = this.auditsInFlight.get(t);
            if (entry && (!withHistory || entry.withHistory)) {
                return false;
            }
            const records = this.testAudits.get(t);
            return !records || (withHistory && records.history.length === 1);
        });

        const inFlight = getInFlight();

        if (getMissing().length === 0 && inFlight.size === 0) {
            if (!quiet) {
                this.setAuditQueryLoading(false);
            }
            return;
        }

        if (!quiet) {
            this.setAuditQueryLoading(true);
        }

        // a history fetch must not overlap a latest-only fetch on the same records
        if (inFlight.size) {
            await Promise.allSettled(inFlight);
        }

        const missingTests = getMissing();
        if (missingTests.length) {
            const request = this.fetchAudits(missingTests, withHistory);
            const entry = { request, withHistory: !!withHistory };
            missingTests.forEach(t => this.auditsInFlight.set(t, entry));
            request.finally(() => missingTests.forEach(t => {
                if (this.auditsInFlight.get(t) === entry) {
                    this.auditsInFlight.delete(t);
                }
            })).catch(() => { });
        }

        await Promise.allSettled(getInFlight());

        if (!quiet && this.loaded) {
            this.setAuditQueryLoading(false);
        }
    }

    private async fetchAudits(missingTests: TestNameRef[], withHistory?: boolean) {

        let queryWeeks: number | undefined;
        if (withHistory) {
            const state = this.filterState;
            queryWeeks = state.weeks && state.weeks > defaultQueryWeeks ? state.weeks : defaultQueryWeeks;
        }

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.debug(`Fetching from version ${fetcherVersion.version} test audits`);
            try {
                await fetcherVersion.fetchTestAudit(missingTests, this.testAudits, queryWeeks);
            } catch (reason) {
                console.debug(`Failed to fetch audits from version ${fetcherVersion.version}: ${reason}`);
                // the fetcher leaves an empty placeholder on failure; drop it so the next query retries
                missingTests.forEach(test => {
                    if (this.testAudits.get(test)?.history.length === 0) {
                        this.testAudits.delete(test);
                    }
                });
            }
        }

        if (withHistory) {
            missingTests.forEach(test => {
                const records = this.testAudits.get(test);
                records?.sortRecords();
            });
        }
    }

    // load immutable data for this view session
    private async load() {

        const allStreams = projectStore.projects.map(p => p.streams).flat().filter(s => !!s).map(s => s!.id);
        const testStreams = this.testStreams = new Map(allStreams.map((s) => [s, new TestStreamRef(s)]));

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.debug(`Fetching from version ${fetcherVersion.version} stream info`)
            await fetcherVersion.fetchStreamsInfo(testStreams);
        }

        // filter out empty streams
        for(const stream of this.testStreams.entries().filter(([, ref]) => ref.tests.length === 0).map(([key,]) => key))
        {
            this.testStreams.delete(stream);
        }

        if (!this.loaded) {
            this.loaded = true;
            // a restored stream may have lost its tests since it was saved
            if (this.filterRestored && this.filterState.stream && !this.testStreams.has(this.filterState.stream)) {
                this.filterState.stream = undefined;
                this.setFilterUpdated();
            }
            // nothing from the url or user storage, land on the first stream of the top bar
            if (!this.filterState.stream) {
                const defaultStream = this.getDefaultStream();
                if (defaultStream) {
                    this.filterState.stream = defaultStream;
                    this.queueHistoryReplace();
                    this.setFilterUpdated();
                }
            }
            this.queryStreamUnlessDeferred(this.filterState.stream);
        }
    }

    // first stream with tests following the Horde projects top bar order
    private getDefaultStream(): StreamId | undefined {
        const projects = [...projectStore.projects].sort((a, b) => a.order - b.order);
        for (const project of projects) {
            const navStreams = (project.categories ?? []).filter(c => c.showOnNavMenu).flatMap(c => c.streams);
            const candidates = navStreams.length ? navStreams : (project.streams ?? []).map(s => s.id);
            const found = candidates.find(id => this.testStreams.has(id));
            if (found) {
                return found;
            }
        }
        return undefined;
    }

    @action
    setFilterUpdated() {
        this.filterUpdated++;
    }

    /// Add team (none if empty) to an active team filter
    ensureTeamInFilter(team?: string) {
        const selected = this.filterState.testmeta?.get("team");
        if (!selected?.length) {
            return;
        }

        const value = team || NoMetaValue;
        if (!selected.some(t => t.toLowerCase() === value.toLowerCase())) {
            this.addTestMeta("team", value);
        }
    }

    /// clone of the latest audit, or a default one with the schedule enabled
    startAuditFrom(test: TestNameRef): TestAudit {
        return this.testAudits.get(test)?.getLatest()?.clone() ?? new TestAudit(test.id, "", new Date(Date.now()), true);
    }

    /// one audit per test from the server's latest, sequential, failures do not abort the rest
    async postAudits(tests: TestNameRef[], mutate: (audit: TestAudit, test: TestNameRef) => void, onProgress?: (test: TestNameRef, ok: boolean, reason?: string) => void): Promise<void> {
        // a failed fetch must not post a blank default
        const fresh: Map<TestNameRef, TestAuditRecords> = new Map();
        try {
            for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
                await fetcherVersion.fetchTestAudit(tests, fresh);
            }
        } catch (reason) {
            console.debug(`Failed to fetch audits: ${reason}`);
            tests.forEach(test => onProgress?.(test, false, "Failed to load the audit, nothing posted."));
            return;
        }
        fresh.forEach((records, test) => this.testAudits.set(test, records));

        let posted = 0;
        for (const test of tests) {
            const records = fresh.get(test);
            if (!records) {
                onProgress?.(test, false, "Audits are not supported for this test's version.");
                continue;
            }
            const copy = this.startAuditFrom(test);
            mutate(copy, test);
            if (!await records.post(copy)) {
                onProgress?.(test, false, records.lastError ?? "Request failed.");
                continue;
            }
            // mirror the server until the refetch
            if (copy.team !== undefined) test.team = copy.team;
            if (copy.harness !== undefined) test.harness = copy.harness;
            if (copy.profile !== undefined) test.profile = copy.profile;
            onProgress?.(test, true);
            posted++;
        }

        if (posted) await this.refetchCurrentStreamTests();
    }

    async refetchCurrentStreamTests() {
        const streamRef = this.filterState.stream ? this.testStreams.get(this.filterState.stream) : undefined;
        if (streamRef) {
            for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
                try {
                    await fetcherVersion.refetchStreamTests(streamRef);
                } catch (reason) {
                    console.debug(`Failed to refetch tests from version ${fetcherVersion.version}: ${reason}`);
                }
            }
        }

        // refs are shared across streams, so every index follows the refetch and the local patches
        this.testStreams.forEach(stream => stream.refreshTestMeta());
        this.setFilterUpdated();
        // the url filter may not change, the views recompute on the search signal
        this.setSearchUpdated();
    }

    @action
    setSearchUpdated() {
        this.searchUpdated++;
    }

    @action
    setCheckSearchUpdated() {
        this.checkSearchUpdated++;
    }

    @action
    setQueryLoading(value: boolean) {
        this.queryLoading = value;
    }

    @action
    setSubQueryLoading(value: boolean) {
        this.subQueryLoading = value;
    }

    @action
    setTestDataQueryLoading(value: boolean) {
        this.testDataQueryLoading = value;
    }

    @action
    setPhaseQueryLoading(value: boolean) {
        this.phaseQueryLoading = value;
    }

    @action
    setSubPhaseQueryLoading(value: boolean) {
        this.subPhaseQueryLoading = value;
    }

    @action
    setRecipeQueryLoading(value: boolean) {
        this.queryRecipesLoading = value;
    }

    @action
    setAuditQueryLoading(value: boolean) {
        this.queryAuditsLoading = value;
    }

    get stream(): StreamId | undefined {
        return this.filterState.stream;
    }

    get availableStreams(): StreamId[] {
        return  this.testStreams.keys().toArray();
    }

    get availableStatusStreams(): StreamId[] {
        return this.testStatus.keys().toArray();
    }

    getStatusStream(streamId: string): TestStatus | undefined {
        return this.testStatus.get(streamId);
    }

    get selectedStatusStream(): TestStatus | undefined {
        if (!this.filterState.stream) {
            return;
        }
        return this.getStatusStream(this.filterState.stream!);
    }

    @observable
    filterUpdated: number = 0;

    @observable
    searchUpdated: number = 0;

    @observable
    checkSearchUpdated: number = 0;

    @observable
    queryLoading: boolean = false;

    @observable
    subQueryLoading: boolean = false;

    @observable
    testDataQueryLoading: boolean = false;

    @observable
    phaseQueryLoading: boolean = false;

    @observable
    subPhaseQueryLoading: boolean = false;

    @observable
    queryRecipesLoading: boolean = false;

    @observable
    queryAuditsLoading: boolean = false;

    subscribeToFilter() {
        if (this.filterUpdated) { }
    }

    subscribeToSearch() {
        if (this.searchUpdated) { }
    }

    subscribeToQueryLoading() {
        if (this.queryLoading) { }
    }

    subscribeToSubQueryLoading() {
        if (this.subQueryLoading) { }
    }

    subscribeToTestDataQueryLoading() {
        if (this.testDataQueryLoading) { }
    }

    subscribeToPhaseQueryLoading() {
        if (this.phaseQueryLoading) { }
    }

    subscribeToSubPhaseQueryLoading() {
        if (this.subPhaseQueryLoading) { }
    }

    subscribeToRecipesLoading() {
        if (this.queryRecipesLoading) { }
    }

    subscribeToAuditsLoading() {
        if (this.queryAuditsLoading) { }
    }

    private searchCallback?: (search: string, replace?: boolean) => void;
    private filterRestored = false;
    private search: TestDataFilterSearchParams = new TestDataFilterSearchParams();
    filterState: TestDataState = {};

    // whole-stream pass skipped while a session deep link is open, run once it closes
    private streamQueryDeferred = false;

    private nextHistoryReplace?: boolean;

    testStreams: Map<StreamId, TestStreamRef> = new Map();

    testTestData: Map<TestDataId, TestSessionDetails> = new Map();

    testAudits: Map<TestNameRef, TestAuditRecords> = new Map();

    // quantized common commits to land at same time in the views
    commitIdDates = new Map<string, Date>();
    
    private testStatus: Map<StreamId, TestStatus> = new Map();

    // gates the full query
    private fullyQueriedStreams: Set<StreamId> = new Set();
    // streamId/testId pairs pulled on their own
    private partialTestSessions: Set<string> = new Set();
    // in flight, so concurrent callers share one request
    private pendingTestSessions: Map<string, Promise<void>> = new Map();
    // in flight commit date backfills, so concurrent callers share one request
    private pendingCommitBackfills: Map<string, Promise<void>> = new Map();

    loaded = false;

    static instance: TestDataHandler;
}

export class ArtifactFactory {
    constructor(jobId: string, stepId: string) {
        this.jobId = jobId;
        this.stepId = stepId;
    }

    async getJobStepSavedArtifacts(): Promise<GetArtifactResponse | undefined> {
        if (this.artifactV2Response) {
            return this.artifactV2Response;
        }

        const v = await backend.getJobArtifactsV2(undefined, [`job:${this.jobId}/step:${this.stepId}`]);
        const av2 = v?.artifacts.find(a => a.type === "step-saved")
        if (av2) {
            this.artifactV2Response = av2;
            if (av2.id) {
                this.artifactId = av2.id;
            }
        } else {
            console.error("Unable to get step-saved artifacts for test report");
        }

        return this.artifactV2Response;
    }

    async getLink(referencePath: string): Promise<string> {

        await this.getJobStepSavedArtifacts();
        
        return `${backend.serverUrl}/api/v2/artifacts/${this.artifactId}/file?path=${encodeURIComponent(referencePath)}&inline=true`;
    }

    async fetch(referencePath: string): Promise<any> {

        const cacheKey = `job:${this.jobId}/step:${this.stepId}/${referencePath}`;
        const cache = ArtifactFactory.cache.get(cacheKey);
        if (!!cache) {
            return cache;
        }

        const link = await this.getLink(referencePath);

        return new Promise<any>((resolve, reject) => {
            backend.fetch.get(link, {}).then((value) => {
                ArtifactFactory.cache.set(cacheKey, value.data);
                resolve(value.data);
            }).catch((reason) => {
                reject(reason);
            });
        });

    }

    async download(referencePath: string): Promise<void> {
        await this.getJobStepSavedArtifacts();
        if (!!this.artifactId) backend.downloadArtifactV2(this.artifactId, referencePath);
    }

    async downloadZip(referencePaths: string[]) : Promise<void> {
        await this.getJobStepSavedArtifacts();
        if (!!this.artifactId) {
            backend.downloadArtifactZipV2(this.artifactId, {filter: referencePaths})
        }
    }

    private jobId: string;
    private stepId: string;
    private artifactV2Response?: GetArtifactResponse;
    private artifactId?: string;

    private static cache: Map<string, any> = new Map();
}
