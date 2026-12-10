// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { action, makeObservable, observable } from "mobx";
import { TestDataHandler, TestDataVersionRegistrar, TestNameRef } from "./testData";
import { GetAccountEntitlementsResponse } from "horde/backend/Api";
import backend from "horde/backend";
import dashboard from "horde/backend/Dashboard";

type TestTeamId = string;
type StreamId = string;
type WorkflowId = string;

const testHealthWriteAction = "TestHealthWrite";
// scope the server checks for team management
const rootAclScope = "horde";

// resolution rule, mirrors the server's Trim().ToUpperInvariant()
export const teamKey = (text?: string) => (text ?? "").trim().toUpperCase();

const hslToHex = (h: number, s: number, l: number): string => {
    const channel = (n: number) => {
        const k = (n + h / 30) % 12;
        const c = l - s * Math.min(l, 1 - l) * Math.max(-1, Math.min(k - 3, 9 - k, 1));
        return Math.round(c * 255).toString(16).padStart(2, "0");
    };
    return `#${channel(0)}${channel(8)}${channel(4)}`;
};

// readable on both themes
export const randomTeamColor = (): string => hslToHex(Math.floor(Math.random() * 360), 0.55, 0.5);

export class TestTeam {
    constructor(name?: string, id?: string) {
        this.name = name ?? "";
        this.id = id;
    }

    clone(): TestTeam {
        const clone = Object.assign(Object.create(Object.getPrototypeOf(this)), this);
        clone.aliases = this.aliases?.slice();
        clone.owners = this.owners?.slice();
        clone.members = this.members?.slice();
        clone.workflows = this.workflows ? new Map(this.workflows.entries()) : undefined;
        return clone;
    }

    // normalized name and aliases
    get keys(): string[] {
        return [teamKey(this.name), ...(this.aliases ?? []).map(teamKey)].filter(k => k.length > 0);
    }

    hasName(text?: string): boolean {
        const key = teamKey(text);
        return key.length > 0 && this.keys.includes(key);
    }

    id?: TestTeamId;
    name: string;
    aliases?: string[];
    category?: string;
    channel?: string;
    notificationChannel?: string;
    owners?: string[];
    members?: string[];
    workflows?: Map<StreamId, WorkflowId>;
    color?: string;
}

// storage the fetchers index into
export interface ITestTeamData {
    indexTestTeam(team: TestTeamProxy): void;
    unindexTestTeam(team: TestTeamProxy): void;
    getTestTeam(id: TestTeamId): TestTeamProxy | undefined;
}

// versioned record, the fetcher owns the calls
export abstract class TestTeamProxy {
    constructor(item: TestTeam, storage?: ITestTeamData) {
        this._item = item;
        this._storage = storage;
        makeObservable(this);
    }

    // register without an id, update with one
    abstract post(entry: TestTeam): Promise<boolean>;
    abstract delete(): Promise<boolean>;
    abstract get version(): number;

    // keeps this instance live
    reload(item: TestTeam) {
        this._item = item;
        this.setUpdated();
    }

    indexToStorage(storage?: ITestTeamData) {
        if (!!storage) {
            this._storage = storage;
        }
        if (!!this._storage && !!this._item.id) {
            this._storage.indexTestTeam(this);
        }
    }

    protected unindexFromStorage() {
        this._storage?.unindexTestTeam(this);
    }

    hasName(text?: string): boolean {
        return this._item.hasName(text);
    }

    get item() { return this._item }
    get id() { return this._item.id }
    get name() { return this._item.name }
    get aliases() { return this._item.aliases }
    get category() { return this._item.category }
    get owners() { return this._item.owners }
    get members() { return this._item.members }
    get color() { return this._item.color }

    // server message of the last failed call
    lastError?: string;

    protected _item: TestTeam;
    protected _storage?: ITestTeamData;

    @observable
    updated: number = 0;

    @action
    setUpdated() { this.updated++ }
    subscribeUpdate() { if (this.updated) { } }
}

// transaction wrapper, same shape as TestHealthItem
export class TestTeamItem {
    constructor(proxy?: TestTeamProxy, handler?: TestDataHandler) {
        this.proxy = proxy;
        this.handler = handler;
        this.draftColor = proxy ? undefined : randomTeamColor();
        makeObservable(this);
    }

    // set once a draft registers
    proxy?: TestTeamProxy;
    // posts the staged test assignments
    readonly handler?: TestDataHandler;
    private transientCopy?: TestTeam;
    private readonly draftColor?: string;
    // staged assignments, true joins the team, false leaves it
    private readonly testEdits: Map<TestNameRef, boolean> = new Map();
    // failures of the last commit, the edits stay staged
    readonly testErrors: Map<TestNameRef, string> = new Map();

    // cleared by the next edit
    lastError?: string;

    @observable
    updated: number = 0;
    @action
    setUpdated() {
        this.updated += 1;
    }
    subscribeUpdate() {
        if (this.updated) { }
    }

    // the clone keeps the fields the dialog hides, the post replaces the document
    private getOrStartTransaction(): TestTeam {
        if (!this.transientCopy) {
            this.transientCopy = this.proxy?.item.clone() ?? Object.assign(new TestTeam(), { color: this.draftColor });
        }
        this.lastError = undefined;
        return this.transientCopy;
    }

    private get team(): TestTeam | undefined {
        return this.transientCopy ?? this.proxy?.item;
    }

    get isDraft(): boolean {
        return !this.proxy;
    }

    get isTransient(): boolean {
        return this.transientCopy !== undefined || this.testEdits.size > 0;
    }

    get canCommit(): boolean {
        return this.isTransient && this.name.trim().length > 0;
    }

    // the server keeps the old name as alias
    get isRenamed(): boolean {
        return !!this.proxy && !!this.transientCopy && teamKey(this.transientCopy.name) !== teamKey(this.proxy.name);
    }

    // server-side membership, by resolved team
    isMember(test: TestNameRef): boolean {
        return !!this.proxy && testTeamHandler.resolve(test.team)?.id === this.proxy.id;
    }

    // staged assignments by test, true joins the team, false leaves it
    get stagedTests(): ReadonlyMap<TestNameRef, boolean> {
        return this.testEdits;
    }

    // stages a join or a leave, back to the server state drops the edit
    stageTest(test: TestNameRef, join: boolean) {
        if (this.isMember(test) === join) {
            this.testEdits.delete(test);
        } else {
            this.testEdits.set(test, join);
        }
        this.testErrors.delete(test);
        this.lastError = undefined;
        this.setUpdated();
    }

    // the team first, then the test assignments with its name
    async commitTransaction(): Promise<boolean> {
        if (!this.isTransient) return true;

        if (this.transientCopy) {
            const copy = this.transientCopy;
            copy.name = copy.name.trim();

            // keep the edits on failure so the user can retry
            if (!await testTeamHandler.post(this, copy)) {
                this.setUpdated();
                return false;
            }
            this.transientCopy = undefined;
        }

        this.lastError = undefined;
        this.setUpdated();
        return await this.commitTests();
    }

    // failed posts stay staged with their reason, the next commit retries them
    private async commitTests(): Promise<boolean> {
        if (!this.testEdits.size) return true;
        if (!this.handler || !this.proxy) {
            this.lastError = "The test assignments cannot be posted.";
            this.setUpdated();
            return false;
        }

        const handler = this.handler;
        const team = this.proxy.name;
        const edits = new Map(this.testEdits);
        this.testErrors.clear();
        const fail = (test: TestNameRef, reason?: string) => this.testErrors.set(test, reason ?? "Request failed.");
        try {
            await handler.postAudits(Array.from(edits.keys()), (audit, test) => { audit.team = edits.get(test) ? team : ""; },
                (test, ok, reason) => {
                    if (ok) {
                        this.testEdits.delete(test);
                        // a leave keeps the filter as is, none would widen it
                        if (edits.get(test)) handler.ensureTeamInFilter(team);
                    } else {
                        fail(test, reason);
                    }
                });
        } catch (reason) {
            // defensive, the unsettled edits stay retryable
            edits.forEach((_, test) => { if (this.testEdits.has(test) && !this.testErrors.has(test)) fail(test, String(reason)); });
        }

        const failures = this.testErrors.size;
        if (failures) {
            const [first] = this.testErrors.values();
            this.lastError = failures === 1 ? first : `${failures} test assignments failed.`;
        }
        this.setUpdated();
        return !failures;
    }

    discardTransaction() {
        if (this.isTransient) {
            this.transientCopy = undefined;
            this.testEdits.clear();
            this.testErrors.clear();
            this.lastError = undefined;
            this.setUpdated();
        }
    }

    get id() {
        return this.proxy?.id;
    }

    get name() {
        return this.team?.name ?? "";
    }

    set name(value: string) {
        this.getOrStartTransaction().name = value;
        this.setUpdated();
    }

    get aliases() {
        return this.team?.aliases;
    }

    set aliases(value: string[] | undefined) {
        if (value && value.length === 0) value = undefined;
        this.getOrStartTransaction().aliases = value;
        this.setUpdated();
    }

    get category() {
        return this.team?.category;
    }

    set category(value: string | undefined) {
        this.getOrStartTransaction().category = value?.trim() || undefined;
        this.setUpdated();
    }

    get owners() {
        return this.team?.owners;
    }

    set owners(value: string[] | undefined) {
        if (value && value.length === 0) value = undefined;
        this.getOrStartTransaction().owners = value;
        this.setUpdated();
    }

    get members() {
        return this.team?.members;
    }

    set members(value: string[] | undefined) {
        if (value && value.length === 0) value = undefined;
        this.getOrStartTransaction().members = value;
        this.setUpdated();
    }

    get color() {
        return this.team?.color ?? (this.transientCopy ? undefined : this.draftColor);
    }

    set color(value: string | undefined) {
        this.getOrStartTransaction().color = value || undefined;
        this.setUpdated();
    }
}

// registered teams, fetched and posted through the versioned fetchers
class TestTeamHandler implements ITestTeamData {

    constructor() {
        makeObservable(this);
    }

    // once per session, entitlements alongside
    query(): Promise<void> {
        if (!this._query) {
            this._query = this.queryInternal();
        }
        return this._query;
    }

    private async queryInternal() {
        this.setQueryLoading(true);
        let failed = false;
        try {
            const entitlements = backend.getAccountEntitlements()
                .then(response => { this._entitlements = response as GetAccountEntitlementsResponse; })
                .catch(reason => console.debug(`Failed to fetch user entitlements: ${reason}`));

            for (const fetcherVersion of TestDataVersionRegistrar.manifest) {
                try {
                    await fetcherVersion.fetchTestTeams(this);
                } catch (reason) {
                    failed = true;
                    console.debug(`Failed to fetch test teams from version ${fetcherVersion.version}: ${reason}`);
                }
            }

            await entitlements;
            this.setIndexUpdated();
        } finally {
            // a failed fetch retries on the next query
            if (failed) {
                this._query = undefined;
            }
            this.setQueryLoading(false);
        }
    }

    get queried(): boolean {
        return !!this._query && !this.queryLoading;
    }

    // the commit, a draft goes through the newest fetcher
    async post(item: TestTeamItem, entry: TestTeam): Promise<boolean> {
        if (item.proxy) {
            const result = await item.proxy.post(entry);
            if (!result) {
                item.lastError = item.proxy.lastError;
            }
            return result;
        }

        const fetcher = TestDataVersionRegistrar.manifest.reduce((best, f) => !best || f.version > best.version ? f : best, undefined as typeof TestDataVersionRegistrar.manifest[number] | undefined);
        if (!fetcher) {
            console.error("No test data fetcher registered for posting a team");
            item.lastError = "No test data fetcher registered.";
            return false;
        }

        const proxy = await fetcher.postNewTestTeam(this, entry);
        if (!proxy.id) {
            item.lastError = proxy.lastError;
            return false;
        }

        item.proxy = proxy;
        return true;
    }

    async unregister(proxy: TestTeamProxy): Promise<boolean> {
        return await proxy.delete();
    }

    indexTestTeam(team: TestTeamProxy) {
        if (!team.id) {
            console.error("Team has no id");
            return;
        }
        this.teams.set(team.id, team);
        this.keysDirty = true;
        this.signalIndexUpdate();
    }

    unindexTestTeam(team: TestTeamProxy) {
        if (!team.id) {
            console.error("Team has no id");
            return;
        }
        this.teams.delete(team.id);
        this.keysDirty = true;
        this.signalIndexUpdate();
    }

    // the query signals once at the end
    private signalIndexUpdate() {
        if (!this.queryLoading) {
            this.setIndexUpdated();
        }
    }

    getTestTeam(id: TestTeamId): TestTeamProxy | undefined {
        return this.teams.get(id);
    }

    // lazy, first team wins a duplicated key
    private rebuildKeys() {
        this.byKey.clear();
        this.teams.forEach(team => team.item.keys.forEach(key => {
            if (!this.byKey.has(key)) {
                this.byKey.set(key, team);
            }
        }));
        this.keysDirty = false;
    }

    resolve(text?: string): TestTeamProxy | undefined {
        const key = teamKey(text);
        if (key.length === 0) {
            return undefined;
        }
        if (this.keysDirty) {
            this.rebuildKeys();
        }
        return this.byKey.get(key);
    }

    // registered color only
    colorOf(text?: string): string | undefined {
        return this.resolve(text)?.color || undefined;
    }

    // registered owners only
    ownersOf(text?: string): string[] | undefined {
        const owners = this.resolve(text)?.owners;
        return owners?.length ? owners : undefined;
    }

    get all(): TestTeamProxy[] {
        return Array.from(this.teams.values()).sort((a, b) => a.name.localeCompare(b.name));
    }

    // distinct, case-insensitive, spelling of the first team by name
    get categories(): string[] {
        const seen = new Map<string, string>();
        this.all.forEach(team => {
            const category = team.category?.trim();
            if (category && !seen.has(category.toLowerCase())) {
                seen.set(category.toLowerCase(), category);
            }
        });
        return Array.from(seen.values()).sort((a, b) => a.localeCompare(b));
    }

    // owners, admins and TestHealthWrite holders
    canManage(team?: TestTeamProxy): boolean {
        if (!team) {
            return false;
        }
        return this.canManageAll || !!team.owners?.includes(dashboard.userId);
    }

    get canManageAll(): boolean {
        return dashboard.hordeGenericAdmin
            || !!this._entitlements?.administrator
            || !!this._entitlements?.scopes?.some(scope => scope.name === rootAclScope && scope.actions?.includes(testHealthWriteAction));
    }

    @observable
    queryLoading: boolean = false;
    @action
    private setQueryLoading(value: boolean) {
        this.queryLoading = value;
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

    teams: Map<TestTeamId, TestTeamProxy> = new Map();
    private byKey: Map<string, TestTeamProxy> = new Map();
    private keysDirty = true;
    private _query?: Promise<void>;
    private _entitlements?: GetAccountEntitlementsResponse;
}

export const testTeamHandler = new TestTeamHandler();
