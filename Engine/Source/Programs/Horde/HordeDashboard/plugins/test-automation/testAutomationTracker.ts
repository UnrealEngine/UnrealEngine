// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { PreflightNavInfo } from './testAutomationUserStorage';

export const ISSUES_PARAM = 'issues';
export const ISSUE_PARAM = 'issue';
export const PREFLIGHT_FAILURES_PARAM = 'failures';
export const PREFLIGHT_FAILURE_PARAM = 'failure';
export const COMPARE_PARAM = 'compare';
export const ENV_PARAM = 'env';
export const ENV_STREAM_PARAM = 'envstream';
export const LEGACY_ISSUES_FLAG = '1';

// the search params decoder splits on '~', so a key containing one comes back as an array
export const searchParamString = (value: string | string[] | null | undefined): string | undefined =>
    Array.isArray(value) ? value.join('~') : value ?? undefined;

export type IssuesParamResolution = { issues?: string, changed: boolean };

// Old links used issues=1 plus grid=<test>; the test id now lives in issues itself.
export const resolveIssuesParam = (issues: string | undefined, grid: string | undefined): IssuesParamResolution => {
    if (issues === LEGACY_ISSUES_FLAG) {
        return { issues: grid, changed: true };
    }
    return issues === undefined ? { changed: false } : { issues, changed: false };
};

export const getSummaryUrl = (streamId: string): string => {
    return `/test-automation?${new URLSearchParams({ stream: streamId })}`;
};

export const getTrackerUrl = (target: { testId: string, issueKey?: string, sessionId?: string, envKey?: string, envStreamId?: string }): string => {
    const params = new URLSearchParams();
    if (target.sessionId) {
        params.set('session', target.sessionId);
    }
    params.set(ISSUES_PARAM, target.testId);
    if (target.issueKey) {
        params.set(ISSUE_PARAM, target.issueKey);
    }
    if (target.envKey && target.envStreamId) {
        params.set(ENV_PARAM, target.envKey);
        params.set(ENV_STREAM_PARAM, target.envStreamId);
    }
    return `/test-automation?${params.toString()}`;
};

export const metaKeyOf = (values: string[]): string => values.join('/').toLowerCase();

// the Envs filter label, shared by the tracker focus, the filter def and the issue context
export const metaLabelOf = (values: readonly string[]): string => values.join(' / ');

export type TrackerFocus = { streamId: string, metaKey: string, label: string };

export const buildTrackerFocus = (details?: { streamId: string, meta?: { getValues(): string[] } }): TrackerFocus | undefined => {
    if (!details?.meta) {
        return undefined;
    }
    const values = details.meta.getValues();
    return { streamId: details.streamId, metaKey: metaKeyOf(values), label: metaLabelOf(values) };
};

// the focus for the env URL params, undefined when the key matches no metadata
export const trackerFocusFromParams = (envKey: string | undefined, envStreamId: string | undefined, metas: { getValues(): string[] }[]): TrackerFocus | undefined => {
    if (!envKey || !envStreamId) {
        return undefined;
    }
    const meta = metas.find(m => metaKeyOf(m.getValues()) === envKey);
    return buildTrackerFocus(meta ? { streamId: envStreamId, meta } : undefined);
};

export const isFocusedMeta = (focus: TrackerFocus, values: string[]): boolean => metaKeyOf(values) === focus.metaKey;

// compared by value, not identity
export const isSameFocus = (a?: TrackerFocus, b?: TrackerFocus): boolean => a?.streamId === b?.streamId && a?.metaKey === b?.metaKey;

// one environment in one stream
export const focusScopeKey = (streamId: string, metaKey: string): string => `${streamId}|${metaKey}`;

// true when the issue reproduced on the focused environment in the focused stream
export const isInFocusScope = (focus: TrackerFocus, reproducedKeys: readonly string[]): boolean =>
    reproducedKeys.includes(focusScopeKey(focus.streamId, focus.metaKey));

// the session param alone picks the session host, loaded or not, unless loaded data belongs to another test
export const trackerHostKind = (input: { sessionId?: string, sessionLoaded: boolean, sessionMatchesTest: boolean, grid: boolean }): 'session' | 'grid' | 'summary' => {
    if (input.sessionId && (!input.sessionLoaded || input.sessionMatchesTest)) return 'session';
    return input.grid ? 'grid' : 'summary';
};

export type Counts = { knownIssueCount: number, unacknowledgedCount: number };

export const sessionTrackerTarget = (input: { preflight: boolean, hasFailure: boolean, historyCounts: Counts, preflightCounts: Counts }): Counts | undefined => {
    if (!input.hasFailure) return undefined;
    return input.preflight ? input.preflightCounts : input.historyCounts;
};

// a URL key is external unless the panel shows it or it is the pre-write key the panel's own write has yet to replace
export const initialIssueKeyFor = (input: { urlKey?: string, selectedKey?: string, staleKey?: { key?: string } }): string | undefined => {
    if (input.urlKey === undefined || input.urlKey === input.selectedKey) return undefined;
    if (input.staleKey && input.urlKey === input.staleKey.key) return undefined;
    return input.urlKey;
};

// URL wins; the saved key only applies to the session it was saved for
export function initialFailureKey(urlKey: string | undefined, saved: PreflightNavInfo | undefined, testDataId: string): string | undefined {
    if (urlKey) return urlKey;
    return saved?.testDataId === testDataId ? saved.failureKey : undefined;
}
