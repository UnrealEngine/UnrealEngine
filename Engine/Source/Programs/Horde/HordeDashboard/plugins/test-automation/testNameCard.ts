// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { displayOwners, ownersInherited } from './testOwners';

export interface TestCardRef {
    key: string;
    name: string;
    intent?: string;
    team?: string;
    harness?: string;
    profile?: string;
}

export interface TestCardAudit {
    intent?: string;
    team?: string;
    harness?: string;
    profile?: string;
    owners?: string[];
}

export interface TestCardRecords {
    getLatest(): TestCardAudit | undefined;
}

export interface TestCardOwner {
    id: string;
    name?: string;
}

export interface TestCardModel {
    team?: string;
    harness?: string;
    profile?: string;
    intent?: string;
    owners?: ({ pending: true } | { entries: TestCardOwner[] }) & { inherited?: true };
}

export function buildTestNameCard(
    ref: TestCardRef,
    records: TestCardRecords | undefined,
    userName: (id: string) => string | undefined,
    settled = false,
    teamOwners?: (team: string) => string[] | undefined
): TestCardModel {
    const audit = records?.getLatest();
    const card: TestCardModel = {};
    for (const key of ['team', 'harness', 'profile', 'intent'] as const) {
        const value = audit?.[key] ?? ref[key];
        if (value) card[key] = value;
    }

    // Unknown audit: team owners would flash before the real owners load.
    const auditKnown = !!audit || settled;
    const teamIds = auditKnown && card.team ? teamOwners?.(card.team) : undefined;
    const ids = displayOwners(audit?.owners, teamIds);
    const entries = ids?.map(id => ({ id, name: userName(id) }));
    if (entries?.length) {
        const inherited = ownersInherited(audit?.owners, teamIds) ? { inherited: true as const } : {};
        card.owners = !settled && entries.some(e => e.name === undefined) ? { pending: true, ...inherited } : { entries, ...inherited };
    }
    return card;
}
