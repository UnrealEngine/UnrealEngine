import { isNumber } from '@datadog/browser-core';
import { action, makeObservable, observable, reaction } from 'mobx';
import { TestOutcome } from './api';
import { projectStore } from 'horde/backend/ProjectStore';

const defaultQueryWeeks = 2;
const filterRefreshMS = 200;

type StreamId = string;
type TestId = string;
type MetaId = string;
type TagId = string;
type TestSessionId = string;

// TestData Version registration
interface TestVersionFetcher {

    get version(): string;

    /// fetch stream information and populate stream map
    fetchStreamsInfo(streamMap: Map<string, TestStreamRef>): Promise<void>;

    /// fetch test sessions and populate test status session
    fetchTestSessions(streamRef: TestStreamRef, status: TestStatus, weeks: number, onAdd?: (session: TestSessionResult) => void): Promise<void>;

}

export class TestDataVersionRegistrar {

    private static _manifest: TestVersionFetcher[] = [];

    static register(fetcher: TestVersionFetcher) {
        if (TestDataVersionRegistrar._manifest.find(f => f.version === fetcher.version)) {
            console.warn(`${fetcher.version} already registered`);
        } else {
            TestDataVersionRegistrar._manifest.push(fetcher);
        }
    }

    static get manifest(): ReadonlyArray<TestVersionFetcher> {
        return TestDataVersionRegistrar._manifest;
    }

}

export class TestSessionResult {
    constructor(id: string, start: Date, duration: string, commitId: string, commitOrder: number, nameRef: string, metadataId: string, streamId: string, outcome: TestOutcome, testDataId?: string) {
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
        this.phaseSucceededCount = 0;
        this.phaseFailedCount = 0;
        this.phaseUnspecifiedCount = 0;
    }

    id: TestSessionId;
    start: Date;
    duration: string;
    commitId: string;
    commitOrder: number;
    nameRef: TestId;
    metadataId: MetaId;
    streamId: StreamId
    outcome: TestOutcome;
    phaseSucceededCount: number;
    phaseFailedCount: number;
    phaseUnspecifiedCount: number;
    jobId?: string;
    stepId?: string;
    testDataId?: string;
}

export class TestSessionStatus {
    constructor(test: TestNameRef) {
        this.test = test;
        this.history = [];
    }

    addSession(session: TestSessionResult) {
        this.history.push(session);
    }

    getLastSession(): TestSessionResult | undefined {
        if (!this.history.length) {
            return;
        }
        return this.history[0];
    }

    sortSessions() {
        /// sort session history by commit order descending
        this.history.sort((a, b) => b.commitOrder - a.commitOrder);
    }

    history: TestSessionResult[];
    test: TestNameRef;
}

export type Metadata = { [Key in string]: string | undefined };
export type MetadataFilter = Map<string, string[]>;

// query states
type TestDataState = {
    stream?: string;
    tests?: string[];
    tags?: string[];
    metadata?: MetadataFilter;
    weeks?: number;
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

export class TestNameRef {
    constructor(id: string, key: string, name: string, version: number) {
        this.id = id;
        this.key = name;
        this.name = name;
        this.version = version;
        this.lowerKey = this.key.toLowerCase();
        this.lowerName = this.name.toLowerCase();
    }

    isMatch(toMatch: string): boolean {
        return toMatch.charAt(0) === '#'? this.lowerName === toMatch.substring(1) || this.lowerKey === toMatch.substring(1) : this.lowerName.includes(toMatch) || this.lowerKey.includes(toMatch);
    }

    updateTags(tags: TestTagRef[]) {
        const newTags = new Set<TestTagRef>(tags);
        this.tagRefs = this.tagRefs? this.tagRefs.union(newTags) : newTags;
    }

    includesTags(toMatch: string[]): boolean {
        return toMatch.every(tag => this.tagRefs?.values().some(r => r.isMatch(tag)));
    }

    id: TestId;
    key: string;
    name: string;
    version: number;
    tagRefs?: Set<TestTagRef>;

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

    isMatch(metaFilter: MetadataFilter): boolean {
        for (const [key, values] of metaFilter.entries()) {
            const thisValue = this.entries[key];
            if (!thisValue) {
                // missing key
                return false;
            }
            const toValidate = values.some((v) => v.indexOf('+') > -1) ? [thisValue] : thisValue.split('+');
            if (!toValidate.some((v) => values.includes(v))) {
                return false;
            }
        }
        return true;
    }

    id: MetaId;
    version: number;
    entries: Metadata;
    orderedKeys: string[];
    orderedValues: string[];

    private static keysOrderPriority = ["Project", "BuildTarget", "Platform"]; // Should those be set from a config?
    private static valuesToIgnore = new Set(["default", "Default"]);

    private static globalMap: Map<string, MetadataRef> = new Map();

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

    getMetadata(): MetadataRef[] {
        return this.sessions.keys().toArray();
    }

    includesMetadata(metaRef: MetadataRef): boolean {
        return this.sessions.has(metaRef);
    }

    includesAnyMetadata(metaRefs: Set<MetadataRef>): boolean {
        return metaRefs.keys().some((meta) => this.sessions.has(meta));
    }

    getMetadataLastSessions(): [MetadataRef, TestSessionResult][] {
        return this.sessions.entries().filter(([meta, status]) => status.history.length > 0).map(([meta, status]) => [meta, status.getLastSession()!] as [MetadataRef, TestSessionResult]).toArray();
    }

    sortSessions() {
        for (const status of this.sessions.values()) {
            status.sortSessions();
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

    getLastSession(testNameRef: TestNameRef, metaRef: MetadataRef): TestSessionResult | undefined {
        return this.tests.get(testNameRef)?.getLastSession(metaRef);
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
    }

    addTest(item: TestNameRef) {
        this.tests.push(item);
        this.testNames.add(item.name);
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

    getAllTagNames(): string[] {
        return  this.tagNames.keys().toArray();
    }

    getMatchingTests(toMatchNames?: string[], toMatchTags?: string[]): Set<TestNameRef> {
        const lowerToMatchNames = toMatchNames?.map((i) => i.toLowerCase());
        const lowerToMatchTags = toMatchTags?.map((i) => i.toLowerCase());
        const matches: Set<TestNameRef> = new Set();
        this.tests.forEach((test) => {
            const isMatchNames = !lowerToMatchNames || lowerToMatchNames.some((key) => test.isMatch(key));
            const isMatchTags = !lowerToMatchTags || test.includesTags(lowerToMatchTags);
            if (isMatchNames && isMatchTags) {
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

    id: StreamId;
    tests: TestNameRef[];
    meta: MetadataRef[];
    tags: TestTagRef[];

    private testNames: Set<string>;
    private metadataMap: Map<string, Set<string>>;
    private tagNames: Set<string>;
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
        if (typeof items === "string") {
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
        // setup a reaction on filterUpdated to debounce the filter refresh
        reaction(
            () => this.filterUpdated,
            () => this.updateFilter(),
            { delay: filterRefreshMS }
        );
    }

    async initialize(search: string, searchCallback?: (search: string) => void) {
        this.filterState = this.filterFromSearch(search);
        this.searchCallback = searchCallback;
        this.checkSearchCallback(search);
        await this.load();
    }

    clear() {
        this.searchCallback = undefined;
        this.filterState = {};
        this.search = new TestDataFilterSearchParams();
        this.testStreams = new Map();
        this.commitIdDates = new Map();
        this.testStatus = new Map();
        this.loaded = false;
    }

    syncSearchParam(search: string) {
        if (search != this.search.toString()) {
            this.filterState = this.filterFromSearch(search);
            this.setSearchUpdated();
        }
    }

    private checkSearchCallback(previous: string) {
        if (this.searchCallback && previous != this.search.toString()) {
            this.searchCallback(this.search.toString());
        }
    }

    setSearchParam(key: string, value: string) {
        const previous = this.search.toString();
        this.search.set(key, null, value);
        this.checkSearchCallback(previous);
    }

    removeSearchParam(key: string) {
        const previous = this.search.toString();
        this.search.delete(key);
        this.checkSearchCallback(previous);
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
        const testNameRefs = testStreamRef!.getMatchingTests(state.tests, state.tags);

        return testStatus!.getMatchingTests(testNameRefs, metaRefs).sort((a, b) => a.name.localeCompare(b.name));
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

    private updateFilter() {
        if (this.checkUpdateFilter()) {
            this.setSearchUpdated();
            if (this.searchCallback) {
                this.searchCallback(this.search.toString());
            }
        }
    }

    private checkUpdateFilter(): boolean {
        const state = this.filterState;
        state.weeks = state.weeks ? state.weeks : undefined;
        state.stream = state.stream ? state.stream : undefined;
        state.metadata = state.metadata && state.metadata.size > 0 ? state.metadata : undefined
        state.tests = state.tests?.sort((a, b) => a.localeCompare(b));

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

        const metaKeys = new Set<string>(search.getGroup("meta")?.keys());
        metaKeys.union(new Set(state.metadata?.keys())).keys().forEach(key => {
            needUpdate = needUpdate || search.get('meta', key)?.toString() !== state.metadata?.get(key)?.toString();
            search.set("meta", key, state.metadata?.get(key));
        });

        if (needUpdate) {
            this.query(state.stream);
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
        const tests = search.get("tests") ?? undefined;
        const weeks = search.get("weeks") ?? undefined;

        state.stream = stream && stream.length > 0? stream[0] : undefined;
        state.metadata = metadata && metadata.size > 0 ? metadata : undefined;
        state.tests = tests;
        state.weeks = weeks && weeks.length > 0 ? parseInt(weeks[0]) : defaultQueryWeeks;
        if (typeof (state.weeks) !== "number") {
            state.weeks = defaultQueryWeeks;
        }

        return state;
    }

    async query(streamId?: StreamId, isSubQuery: boolean = false) {

        if (!streamId || !this.testStreams.has(streamId) || this.testStatus.has(streamId)) {
            isSubQuery? this.setSubQueryLoading(false): this.setQueryLoading(false);
            return;
        }

        isSubQuery? this.setSubQueryLoading(true): this.setQueryLoading(true);

        const state = this.filterState;
        const commitIdDates = this.commitIdDates
        const testStreamRef: TestStreamRef = this.testStreams.get(streamId)!;
        const testStatus = new TestStatus();
        this.testStatus.set(streamId, testStatus);

        const aggregateCommitDates = (session: TestSessionResult) => {
            /// Update uniform commit dates
            const date = commitIdDates.get(session.commitId);
            const rdate = session.start;
            // Use the latest date for summary, otherwise gets confusing when a CL spans days
            if (!date || date.getTime() < rdate.getTime()) {
                commitIdDates.set(session.commitId, rdate);
            }
        }

        const queryWeeks = state.weeks && state.weeks > defaultQueryWeeks ? state.weeks : defaultQueryWeeks;

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.log(`Fetching from ${fetcherVersion.version} test sessions`)
            await fetcherVersion.fetchTestSessions(testStreamRef, testStatus, queryWeeks, aggregateCommitDates);
        }

        /// sort session history by commit order descending
        testStatus.sortSessions();

        if (this.loaded) {
            isSubQuery? this.setSubQueryLoading(false): this.setQueryLoading(false);
            !isSubQuery && this.setSearchUpdated();
        }
    }

    // load immutable data for this view session
    private async load() {

        const allStreams = projectStore.projects.map(p => p.streams).flat().filter(s => !!s).map(s => s!.id);
        const testStreams = this.testStreams = new Map(allStreams.map((s) => [s, new TestStreamRef(s)]));

        for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
            console.log(`Fetching from ${fetcherVersion.version} stream info`)
            await fetcherVersion.fetchStreamsInfo(testStreams);
        }

        if (!this.loaded) {
            this.loaded = true;
            this.query(this.filterState.stream);
        }
    }

    @action
    setFilterUpdated() {
        this.filterUpdated++;
    }

    @action
    setSearchUpdated() {
        this.searchUpdated++;
    }

    @action
    setQueryLoading(value: boolean) {
        this.queryLoading = value;
    }

    @action
    setSubQueryLoading(value: boolean) {
        this.subQueryLoading = value;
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
    queryLoading: boolean = false;

    @observable
    subQueryLoading: boolean = false;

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

    private searchCallback?: (search: string) => void;
    private search: TestDataFilterSearchParams = new TestDataFilterSearchParams();
    filterState: TestDataState = {};

    testStreams: Map<StreamId, TestStreamRef> = new Map();

    // quantized common commits to land at same time in the views
    commitIdDates = new Map<string, Date>();
    
    private testStatus: Map<StreamId, TestStatus> = new Map();

    loaded = false;

    static instance: TestDataHandler;
}
