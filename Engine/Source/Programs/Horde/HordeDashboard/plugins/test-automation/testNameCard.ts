// Copyright Epic Games, Inc. All Rights Reserved.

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
    owners?: { pending: true } | { entries: TestCardOwner[] };
}

export function buildTestNameCard(
    ref: TestCardRef,
    records: TestCardRecords | undefined,
    userName: (id: string) => string | undefined,
    settled = false
): TestCardModel {
    const audit = records?.getLatest();
    const card: TestCardModel = {};
    for (const key of ['team', 'harness', 'profile', 'intent'] as const) {
        const value = audit?.[key] ?? ref[key];
        if (value) card[key] = value;
    }

    const entries = audit?.owners?.map(id => ({ id, name: userName(id) }));
    if (entries?.length) {
        card.owners = !settled && entries.some(e => e.name === undefined) ? { pending: true } : { entries };
    }
    return card;
}
