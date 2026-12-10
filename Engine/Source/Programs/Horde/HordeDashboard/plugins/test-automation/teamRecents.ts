// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { compareRecencyDesc } from "./teamStats";
import { HubRecentTeams, StoreKey, userStorage } from "./testAutomationUserStorage";

export const MAX_RECENT_TEAMS = 50;

const DAY = /^\d{4}-\d{2}-\d{2}$/;

// the user's local day, toISOString would give the UTC one
export const localDateString = (date: Date): string =>
    `${date.getFullYear()}-${String(date.getMonth() + 1).padStart(2, '0')}-${String(date.getDate()).padStart(2, '0')}`;

// local storage may hold anything, only valid days up to today are kept
export function readRecents(raw: unknown, today: string): HubRecentTeams {
    if (!raw || typeof raw !== 'object' || Array.isArray(raw)) {
        return {};
    }
    const entries = Object.entries(raw as Record<string, unknown>);
    const valid = entries.filter(([, day]) => typeof day === 'string' && DAY.test(day) && day <= today) as [string, string][];
    return Object.fromEntries(valid);
}

// over the cap the most recent entries stay, the viewed ids on a tie
export function recordViews(stored: unknown, ids: readonly string[], today: string): HubRecentTeams {
    const others = Object.entries(readRecents(stored, today)).filter(([id]) => !ids.includes(id));
    const entries = [...ids.map(id => [id, today] as [string, string]), ...others];
    entries.sort((a, b) => compareRecencyDesc(a[1], b[1]));
    return Object.fromEntries(entries.slice(0, MAX_RECENT_TEAMS));
}

// read by the ordering so rows do not move under the cursor; the sidebar refreshes it on mount
let snapshot: HubRecentTeams = {};

export const refreshTeamRecents = () => {
    snapshot = readRecents(userStorage.getItem(StoreKey.HubRecentTeams), localDateString(new Date()));
};

export const teamRecency = (team?: { id?: string }): string | undefined => team?.id ? snapshot[team.id] : undefined;

export const recordTeamViews = (ids: readonly string[], today: string) => {
    userStorage.setItem(StoreKey.HubRecentTeams, recordViews(userStorage.getItem(StoreKey.HubRecentTeams), ids, today));
};
