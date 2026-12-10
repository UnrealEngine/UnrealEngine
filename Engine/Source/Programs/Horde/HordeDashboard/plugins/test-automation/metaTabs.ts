// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type MetaTabEntry = { key: string, label: string, outcomeColor?: string, current?: boolean, fingerprint?: string };

export type MetaTab = MetaTabEntry & { selected: boolean, title: string };

const metaTabTitle = (label: string, entry: MetaTabEntry): string => {
    return label + (entry.current ? ' (above session)' : '');
};

export const buildMetaTabs = (entries: MetaTabEntry[], selectedKey?: string): MetaTab[] => {
    return entries.map(entry => {
        const label = entry.label || entry.key;
        return { ...entry, label, selected: entry.key === selectedKey, title: metaTabTitle(label, entry) };
    });
};

// the grid's square tag: a bang and the first two characters of the error fingerprint
export const fingerprintTag = (fingerprint?: string): string | undefined => fingerprint ? `!${fingerprint.substring(0, 2)}` : undefined;

export const matchKnownIssue = <T extends { errorFingerprints: string[] }>(issues: T[], fingerprint?: string): T | undefined => {
    return fingerprint ? issues.find(issue => issue.errorFingerprints.includes(fingerprint)) : undefined;
};

export const CHIP_UNIT = 20;

// the grid header's heuristic: too tight when the label has more than two chars per 20px unit
export const isChipTooTight = (value: string, width?: number): boolean => !!width && value.length / (width / CHIP_UNIT) > 2;
