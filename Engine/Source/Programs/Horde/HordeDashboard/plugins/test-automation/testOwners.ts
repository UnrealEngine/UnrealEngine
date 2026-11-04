// Copyright Epic Games, Inc. All Rights Reserved.

// Returns one of the input references so callers can key React deps on it.
export function displayOwners(own?: string[], team?: string[]): string[] | undefined {
    if (own?.length) return own;
    if (team?.length) return team;
    return undefined;
}

// Matches the Owners cell: user name, else the id.
export function firstOwnerLabel(ids: string[] | undefined, userName: (id: string) => string | undefined): string {
    const id = ids?.[0];
    return id === undefined ? "" : userName(id) ?? id;
}

export function ownersInherited(own?: string[], team?: string[]): boolean {
    return !own?.length && !!team?.length;
}
