// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

const MAX_NAMES = 3;

// distinct tests in first-seen order, each with the ids of the streams listing it
export const indexStreamTests = <T>(streams: Iterable<{ id: string, tests: readonly T[] }>): { tests: T[], streamsOf: Map<T, string[]> } => {
    const tests: T[] = [];
    const streamsOf = new Map<T, string[]>();
    for (const stream of streams) {
        for (const test of stream.tests) {
            let ids = streamsOf.get(test);
            if (!ids) {
                ids = [];
                streamsOf.set(test, ids);
                tests.push(test);
            }
            ids.push(stream.id);
        }
    }
    return { tests, streamsOf };
};

export const otherStreamsHint = (
    streams: readonly string[] | undefined, selected: string | undefined, nameOf: (id: string) => string
): string | undefined => {
    if (!selected || !streams?.length || streams.includes(selected)) return undefined;
    const names = streams.map(nameOf).sort((a, b) => a.localeCompare(b));
    const shown = names.slice(0, MAX_NAMES).join(', ');
    const more = names.length > MAX_NAMES ? ` and ${names.length - MAX_NAMES} more` : '';
    return `Runs in ${shown}${more}`;
};

// hint per test, built once: the stream name lookups and sort are not free in a search over every test
export const otherStreamsHints = <T>(
    streamsOf: ReadonlyMap<T, readonly string[]>, selected: string | undefined, nameOf: (id: string) => string
): ((test: T) => string | undefined) => {
    const cache = new Map<T, string | undefined>();
    return test => {
        if (!cache.has(test)) cache.set(test, otherStreamsHint(streamsOf.get(test), selected, nameOf));
        return cache.get(test);
    };
};
