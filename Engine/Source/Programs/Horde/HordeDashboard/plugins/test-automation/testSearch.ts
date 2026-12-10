// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type SearchQuery = { mode: 'tag', text: string } | { mode: 'name', exact: boolean, text: string };

export type Searchable = { name: string, key: string, tagRefs?: Iterable<{ name: string }> };

// '#' searches tags only, '@' is exact name or key, anything else is a substring
export const parseSearch = (input: string): SearchQuery | undefined => {
    const lower = input.trim().toLowerCase();
    if (lower.startsWith('#')) {
        const text = lower.substring(1).trim();
        return text ? { mode: 'tag', text } : undefined;
    }
    if (lower.startsWith('@')) {
        const text = lower.substring(1).trim();
        return text ? { mode: 'name', exact: true, text } : undefined;
    }
    return lower ? { mode: 'name', exact: false, text: lower } : undefined;
};

const tagNames = (ref: Searchable): string[] => {
    const names: string[] = [];
    for (const tag of ref.tagRefs ?? []) names.push(tag.name);
    return names;
};

// undefined = no match, lower is better: exact 0, prefix 1, contains 2 (tag mode has no contains)
export const rankSearch = (ref: Searchable, query: SearchQuery): number | undefined => {
    if (query.mode === 'tag') {
        let rank: number | undefined;
        for (const tag of ref.tagRefs ?? []) {
            const name = tag.name.toLowerCase();
            if (name === query.text) return 0;
            if (name.startsWith(query.text)) rank = 1;
        }
        return rank;
    }
    const name = ref.name.toLowerCase(), key = ref.key.toLowerCase();
    if (name === query.text || key === query.text) return 0;
    if (query.exact) return undefined;
    if (name.startsWith(query.text) || key.startsWith(query.text)) return 1;
    return name.includes(query.text) || key.includes(query.text) ? 2 : undefined;
};

// exact first, then prefix, alphabetical within each
export const matchedTags = (ref: Searchable, query: SearchQuery): string[] => {
    if (query.mode !== 'tag') return [];
    const hits = tagNames(ref).filter(n => n.toLowerCase().startsWith(query.text));
    const exact = (n: string) => n.toLowerCase() === query.text ? 0 : 1;
    return hits.sort((a, b) => exact(a) - exact(b) || a.localeCompare(b));
};
