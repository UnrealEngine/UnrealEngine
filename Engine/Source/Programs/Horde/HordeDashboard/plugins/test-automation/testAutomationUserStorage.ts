// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { TestDataState } from "./testData";

export type IssueNavInfo = { issueKey?: string, selectedKeys?: string[] };
export type IssueFilterState = { values: Map<string, Set<string>>, text: Map<string, string>, showResolved?: boolean };
export type PhaseNavInfo = { key: string, testId: string };
export type PreflightNavInfo = { testDataId: string, failureKey: string };
export type HubTeamListOptions = { showNoResult?: boolean };
export type HubRecentTeams = Record<string, string>;

export enum StorageType {
    Transient,
    Local
}

export interface StoreKeyDef<T> {
    readonly id: string;
    readonly storage: StorageType;
    readonly _type?: T;
}

function key<T>(id: string, storage: StorageType): StoreKeyDef<T> {
    return { id, storage };
}

export const StoreKey = {
    HistoryToCompare: key<string | undefined>("historyToCompare", StorageType.Local),
    SummaryExpandedCards: key<Map<string, boolean>>("summaryExpandedCards", StorageType.Transient),
    HealthDetailsTransaction: key<any>("healthDetailsTransaction", StorageType.Transient),
    IssueNavInfo: key<IssueNavInfo | undefined>("issueNavInfo", StorageType.Transient),
    // global (not per-test), sticky across mounts, never auto-cleared
    IssueFilterState: key<IssueFilterState | undefined>("issueFilterState", StorageType.Transient),
    // top-bar and team filters including the stream, reapplied when the hub opens
    HubFilterState: key<TestDataState | undefined>("hubFilterState", StorageType.Local),
    // lowercase categories expanded in the sidebar team list
    HubTeamGroupsExpanded: key<string[] | undefined>("hubTeamGroupsExpanded", StorageType.Local),
    // sidebar team list options
    HubTeamListOptions: key<HubTeamListOptions | undefined>("hubTeamListOptions", StorageType.Local),
    // team id -> local day (YYYY-MM-DD) the team was last viewed
    HubRecentTeams: key<HubRecentTeams | undefined>("hubRecentTeams", StorageType.Local),
    PhaseNavInfo: key<PhaseNavInfo | undefined>("phaseNavInfo", StorageType.Transient),
    PreflightNavInfo: key<PreflightNavInfo | undefined>("preflightNavInfo", StorageType.Transient),
    IssueDetailsHeight: (suffix: string) => key<number | undefined>(`issueDetailsHeight-${suffix}`, StorageType.Transient)
};

interface KeyValueStore {
    getItem(id: string, initializer?: () => any): any;
    setItem(id: string, value: any): void;
}

class TransientStorage implements KeyValueStore {
    getItem(id: string, initializer?: () => any): any {
        if (!this.blackboard.has(id) && !!initializer) {
            this.blackboard.set(id, initializer());
        }

        return this.blackboard.get(id);
    }

    setItem(id: string, value: any) {
        this.blackboard.set(id, value);
    }

    private blackboard = new Map<string, any>();
}

const LOCAL_PREFIX = "horde.testAutomation.v1.";

const replacer = (_k: string, v: any) => v instanceof Map ? { __map: Array.from(v.entries()) } : v;
const reviver = (_k: string, v: any) => v && Array.isArray(v.__map) ? new Map(v.__map) : v;
const clone = (value: any) => value === undefined ? undefined : JSON.parse(JSON.stringify(value, replacer), reviver);

class LocalStorage implements KeyValueStore {
    getItem(id: string, initializer?: () => any): any {
        // cache keeps in-place mutations of the same object visible
        if (!this.cache.has(id)) {
            const stored = this.read(id);
            if (stored !== undefined) {
                this.cache.set(id, stored);
            }
        }
        if (!this.cache.has(id) && !!initializer) {
            this.cache.set(id, initializer());
        }
        return this.cache.get(id);
    }

    setItem(id: string, value: any) {
        // snapshot, later in-place mutations of the caller's object must not leak in unsaved
        this.cache.set(id, clone(value));
        this.save(id);
    }

    save(id: string) {
        try {
            const value = this.cache.get(id);
            if (value === undefined) {
                window.localStorage.removeItem(LOCAL_PREFIX + id);
            } else {
                window.localStorage.setItem(LOCAL_PREFIX + id, JSON.stringify(value, replacer));
            }
        } catch (reason) {
            // unavailable or full, fall back to memory only
            console.warn(`User storage: failed to persist ${id}`, reason);
        }
    }

    private read(id: string): any {
        try {
            const raw = window.localStorage.getItem(LOCAL_PREFIX + id);
            return raw === null ? undefined : JSON.parse(raw, reviver);
        } catch (reason) {
            console.warn(`User storage: failed to read ${id}`, reason);
            return undefined;
        }
    }

    private cache = new Map<string, any>();
}

class UserStorage {
    getItem<T>(key: StoreKeyDef<T>, initializer?: () => T): T {
        return this.backend(key).getItem(key.id, initializer);
    }

    setItem<T>(key: StoreKeyDef<T>, value: T) {
        this.backend(key).setItem(key.id, value);
    }

    // persists in-place mutations of a stored object, nothing to do for transient keys
    save<T>(key: StoreKeyDef<T>) {
        if (key.storage === StorageType.Local) {
            this.local.save(key.id);
        }
    }

    private backend(key: StoreKeyDef<any>): KeyValueStore {
        return key.storage === StorageType.Local ? this.local : this.transient;
    }

    private transient = new TransientStorage();
    private local = new LocalStorage();
}

export const userStorage = new UserStorage();
