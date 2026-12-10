// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type ClickLike = { button: number, ctrlKey: boolean, metaKey: boolean, shiftKey: boolean, altKey: boolean };

export const getPhaseViewUrl = (testDataId: string, phaseKey?: string): string => {
    const params = new URLSearchParams({ session: testDataId });
    if (phaseKey) {
        params.set('phase', phaseKey);
    }
    return `/test-automation?${params.toString()}`;
};

export const getJobStepUrl = (jobId: string, stepId?: string): string => {
    return stepId ? `/job/${encodeURIComponent(jobId)}?step=${encodeURIComponent(stepId)}` : `/job/${encodeURIComponent(jobId)}`;
};

export const getSessionHref = (session: { testDataId?: string, jobId?: string, stepId?: string }, phaseKey?: string): string | undefined => {
    if (session.testDataId) {
        return getPhaseViewUrl(session.testDataId, phaseKey);
    }
    if (session.jobId) {
        return getJobStepUrl(session.jobId, session.stepId);
    }
    return undefined;
};

export const isPlainLeftClick = (ev: ClickLike): boolean => {
    return ev.button === 0 && !ev.ctrlKey && !ev.metaKey && !ev.shiftKey && !ev.altKey;
};

export const handleLinkClick = (ev: ClickLike & { preventDefault(): void, stopPropagation(): void }, onNavigate: () => void): boolean => {
    ev.stopPropagation();
    if (!isPlainLeftClick(ev)) {
        return false;
    }
    ev.preventDefault();
    onNavigate();
    return true;
};

export const findSessionById = <T extends { id: string }>(history: ReadonlyArray<T> | undefined, sessionId: string): T | undefined => {
    return history?.find(s => s.id === sessionId);
};

export const hasSessionDeepLink = (params: { has(key: string): boolean }): boolean => params.has('session');
