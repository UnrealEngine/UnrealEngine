// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { IconButton, Modal, Spinner, SpinnerSize, Stack, Text } from "@fluentui/react";
import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { observer } from "mobx-react-lite";
import { TestDataHandler, TestMetaStatus } from "./testData";
import { buildTrackerFocus, ENV_PARAM, ENV_STREAM_PARAM, ISSUE_PARAM, initialIssueKeyFor, ISSUES_PARAM, TrackerFocus, trackerFocusFromParams, trackerHostKind } from "./testAutomationTracker";
import { phaseFiltersContext, StreamSelector } from "./testAutomationCommon";
import { TestIssueType } from "./testIssue";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { TestIssueContext } from "./testAutomationIssueContext";
import { TestIssuesView, NavigateToIssueFn } from "./testAutomationIssueList";
import { TestIssueDetailsPanel } from "./testAutomationIssueDetails";
import { getHordeTheme } from "horde/styles/theme";
import { useWindowSize } from "horde/base/utilities/hooks";
import { projectStore } from "horde/backend/ProjectStore";

const defaultDetailsHeightRatio = 0.6;
const minDetailsHeight = 200;
const minListHeight = 200;

export const TestIssuesSplitPanel: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, heightStorageKey: string, focus?: TrackerFocus, selectedIssueKey?: string, onSelectedIssueChange?: (key?: string) => void, onDismiss?: () => void, onFilterChange?: (testId: string, filters: string[]) => void }> = ({ handler, status, heightStorageKey, focus, selectedIssueKey, onSelectedIssueChange, onDismiss, onFilterChange }) => {
    // each embedding context (modal, pivot tab, ...) persists its own pane height
    const detailsHeightStorageKey = StoreKey.IssueDetailsHeight(heightStorageKey);
    const [selectedState, setSelectedState] = useState<{issue?: TestIssueType, context?: TestIssueContext}>({});
    const selectedStateRef = useRef(selectedState);
    // navigate exposed by the list view, used by the detail panel to select/open a related issue
    const navigateRef = useRef<NavigateToIssueFn>();
    const { height: windowHeight } = useWindowSize();
    const [detailsHeight, setDetailsHeight] = useState<number>(() => {
        const savedHeight = userStorage.getItem(detailsHeightStorageKey);
        return savedHeight ?? Math.max(minDetailsHeight, Math.round(windowHeight * defaultDetailsHeightRatio));
    });
    const detailsHeightRef = useRef(detailsHeight);
    const stopDragRef = useRef<(() => void) | null>(null);
    const containerRef = useRef<HTMLDivElement>(null);
    const [availableHeight, setAvailableHeight] = useState<number>(windowHeight);
    // list keeps its minimum first; details only gets what's left over
    const maxDetailsHeight = Math.max(0, availableHeight - minListHeight);
    const maxDetailsHeightRef = useRef(maxDetailsHeight);

    // keep refs in sync with latest state
    useEffect(() => {
        selectedStateRef.current = selectedState;
    }, [selectedState]);
    useEffect(() => {
        detailsHeightRef.current = detailsHeight;
    }, [detailsHeight]);
    useEffect(() => {
        maxDetailsHeightRef.current = maxDetailsHeight;
    }, [maxDetailsHeight]);

    // measure the panel's real available height instead of assuming the full window
    useEffect(() => {
        const container = containerRef.current;
        if (!container) return;
        const observer = new ResizeObserver((entries) => {
            const height = entries[0]?.contentRect.height;
            if (height) setAvailableHeight(height);
        });
        observer.observe(container);
        return () => observer.disconnect();
    }, []);

    // re-clamp on every available-space change, including the first real measurement after mount
    useEffect(() => {
        setDetailsHeight((current) => Math.min(maxDetailsHeight, Math.max(minDetailsHeight, current)));
    }, [maxDetailsHeight]);

    useEffect(() => {
        // on unmount
        return () => {
            // if the divider is dragged when the panel unmounts, pointerup/pointercancel never reach it
            stopDragRef.current?.();
            if (selectedStateRef.current.issue) {
                // save the selected issue to focus when the component is mounted again
                const info = userStorage.getItem(StoreKey.IssueNavInfo) ?? {};
                userStorage.setItem(StoreKey.IssueNavInfo, { ...info, issueKey: selectedStateRef.current.issue.key });
            }
            // save user's details pane height over to the next mount
            userStorage.setItem(detailsHeightStorageKey, detailsHeightRef.current);
        }
    }, []);

    // the URL key at the panel's last write, stale until the URL key changes to anything
    const staleUrlKeyRef = useRef<{ key?: string } | undefined>(undefined);
    // runs every render: a write that leaves the URL key unchanged triggers no key-change render to settle it
    useEffect(() => { if (staleUrlKeyRef.current && selectedIssueKey !== staleUrlKeyRef.current.key) staleUrlKeyRef.current = undefined });
    const writeSelectedKey = useCallback((key?: string) => {
        staleUrlKeyRef.current = { key: selectedIssueKey };
        onSelectedIssueChange?.(key);
    }, [onSelectedIssueChange, selectedIssueKey]);

    // deselecting stops any active drag too, so a background poll dismissing the issue can't leave a drag hanging
    const dismissSelection = useCallback(() => {
        stopDragRef.current?.();
        setSelectedState({});
        writeSelectedKey(undefined);
    }, [writeSelectedKey]);

    // drag the divider to resize the details pane; pointer capture keeps tracking it off-element
    const onResizerPointerDown = useCallback((downEvent: React.PointerEvent<HTMLDivElement>) => {
        if (downEvent.button !== 0) return; // only drag on the primary button
        downEvent.preventDefault();
        const target = downEvent.currentTarget;
        target.setPointerCapture(downEvent.pointerId);
        const detailsElement = target.nextElementSibling as HTMLElement | null;

        const startY = downEvent.clientY;
        const startHeight = detailsHeightRef.current;
        let latestHeight = startHeight;
        const previousUserSelect = document.body.style.userSelect;
        document.body.style.userSelect = 'none';

        const onPointerMove = (moveEvent: PointerEvent) => {
            latestHeight = Math.min(maxDetailsHeightRef.current, Math.max(minDetailsHeight, startHeight + (startY - moveEvent.clientY)));
            // mutate the DOM directly during the drag so we don't re-render (and re-render children) on every pointermove
            if (detailsElement) detailsElement.style.height = `${latestHeight}px`;
        };
        // pointer capture is auto-released by the browser on pointerup/pointercancel, so no explicit release here
        const stopDrag = () => {
            document.body.style.userSelect = previousUserSelect;
            target.removeEventListener('pointermove', onPointerMove);
            target.removeEventListener('pointerup', stopDrag);
            target.removeEventListener('pointercancel', stopDrag);
            stopDragRef.current = null;
            setDetailsHeight(latestHeight); // commit once, for render + persistence
        };
        stopDragRef.current = stopDrag;
        target.addEventListener('pointermove', onPointerMove);
        target.addEventListener('pointerup', stopDrag);
        target.addEventListener('pointercancel', stopDrag);
    }, []);

    const theme = getHordeTheme();

    return <div ref={containerRef} style={{display: 'flex', flexDirection: 'column', height: '100%', minHeight: 0}}>
                <Stack style={{flex: '1 1 auto', minHeight: 0}}>
                    <TestIssuesView status={status} focus={focus} initialIssueKey={initialIssueKeyFor({ urlKey: selectedIssueKey, selectedKey: selectedState.issue?.key, staleKey: staleUrlKeyRef.current })} handler={handler} onFilterChange={onFilterChange} onDismiss={onDismiss}
                        navigateRef={navigateRef}
                        onSelect={(issue?: TestIssueType, context?: TestIssueContext, force?: boolean) => {
                            const current = selectedStateRef.current;
                            if (issue && !context) console.error("Test Issue Context was not specified!");
                            const next = (!force && current.issue === issue) ? {} : { issue, context: context ?? current.context };
                            setSelectedState(next);
                            writeSelectedKey(next.issue?.key);
                        }}/>
                </Stack>
                { !!selectedState.issue && !!selectedState.context && <>
                    <div onPointerDown={onResizerPointerDown}
                        style={{
                            height: 6, marginTop: 4, marginBottom: 4, flexShrink: 0, cursor: 'row-resize',
                            backgroundColor: theme.palette.neutralLighter, borderRadius: 3, touchAction: 'none'
                        }} />
                    <Stack style={{height: detailsHeight, flexShrink: 0, minHeight: 0}}>
                        <TestIssueDetailsPanel issue={selectedState.issue} statusContext={selectedState.context}
                            onDismiss={dismissSelection}
                            onIssueChange={(issue) => setSelectedState({ issue: issue, context: selectedState.context })}
                            onIssueSelect={(issues, context, force) => navigateRef.current?.(issues, context, force)}
                        />
                    </Stack>
                </> }
            </div>
}

export const TestIssuesModal: React.FC<{ handler: TestDataHandler, title?: string, status?: TestMetaStatus, loading?: boolean, noDataText?: string, streams?: string[], selectedStream?: string, onStreamChange?: (streamId: string) => void, focus?: TrackerFocus, selectedIssueKey?: string, onSelectedIssueChange?: (key?: string) => void, onDismiss: () => void, onFilterChange?: (testId: string, filters: string[]) => void }> = ({ handler, title, status, loading, noDataText, streams, selectedStream, onStreamChange, focus, selectedIssueKey, onSelectedIssueChange, onDismiss, onFilterChange }) => {
    const titleText = title ?? status?.test.name ?? '';
    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 4, width: 'calc(100vw - 300px)', hasBeenOpened: false, top: "80px" } }} onDismiss={() => onDismiss()} >
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack><Text style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>Test Issues - {titleText}</Text></Stack>
                    { !!streams && <Stack style={{ paddingLeft: 12 }}><StreamSelector streams={streams.filter(s => s !== selectedStream)} selected={selectedStream} onClick={(s) => onStreamChange?.(s)} /></Stack> }
                    <Stack grow />
                    <Stack className="Close">
                        <IconButton
                            iconProps={{ iconName: 'Cancel' }}
                            ariaLabel="Close popup modal"
                            onClick={onDismiss}
                        />
                    </Stack>
                </Stack>
                <Stack tokens={{ childrenGap: 1 }} style={{ padding: '4px 8px', overflow: "auto", height: 'calc(100vh - 150px)'} }>
                    { status
                        ? <TestIssuesSplitPanel status={status} handler={handler} focus={focus} selectedIssueKey={selectedIssueKey} onSelectedIssueChange={onSelectedIssueChange} onFilterChange={onFilterChange} onDismiss={onDismiss} heightStorageKey="modal"/>
                        : loading ? <Spinner size={SpinnerSize.medium} /> : <Text>{noDataText}</Text> }
                </Stack>
            </Stack>
        </Modal>
}

export const TestIssuesTrackerHost: React.FC<{ handler: TestDataHandler }> = observer(({ handler }) => {
    // read so the observer re-renders on URL and load changes
    const searchUpdated = handler.searchUpdated;
    const queryLoading = handler.queryLoading;
    const subQueryLoading = handler.subQueryLoading;
    const testDataQueryLoading = handler.testDataQueryLoading;
    const testId = handler.getSearchParam(ISSUES_PARAM) as string | undefined;
    const issueKey = handler.getSearchParam(ISSUE_PARAM) as string | undefined;
    const sessionId = handler.getSearchParam('session') as string | undefined;
    const details = sessionId ? handler.testTestData.get(sessionId) : undefined;
    const [sessionPending, setSessionPending] = useState(() => !!sessionId && details === undefined);
    const kind = trackerHostKind({ sessionId, sessionLoaded: !!details, sessionMatchesTest: !!details && details.test?.id === testId, grid: !!handler.getSearchParam('grid') });
    const sessionHost = kind === 'session';
    const gridHost = kind === 'grid';
    const hasDetails = details !== undefined;
    // the host requests the session itself, the call is cached so a repeat is cheap
    useEffect(() => {
        if (!sessionId || hasDetails) { setSessionPending(false); return }
        let cancelled = false;
        setSessionPending(true);
        handler.queryTestData(sessionId).catch(() => undefined).finally(() => { if (!cancelled) setSessionPending(false) });
        return () => { cancelled = true };
    }, [sessionId, handler, hasDetails]);
    const envKey = handler.getSearchParam(ENV_PARAM) as string | undefined;
    const envStreamId = handler.getSearchParam(ENV_STREAM_PARAM) as string | undefined;
    const envFocused = !!envKey && !!envStreamId;
    const streamId = envFocused ? envStreamId : details && sessionHost ? details.streamId : handler.stream;
    const test = details && sessionHost ? details.test : (testId ? handler.findTestById(testId) : undefined);
    const status = !sessionPending && test && streamId ? handler.getStatusStream(streamId)?.tests.get(test) : undefined;
    const envMetas = envFocused && test ? handler.getStatusStream(envStreamId!)?.tests.get(test)?.getMetadata() : undefined;
    const focus = useMemo(
        () => (envMetas ? trackerFocusFromParams(envKey, envStreamId, envMetas) : undefined) ?? (sessionHost && details ? buildTrackerFocus(details) : undefined),
        [sessionHost, details, envKey, envStreamId, envMetas]);

    if (!testId) {
        return null;
    }

    const streams = !envFocused && !sessionHost && !gridHost && test ? handler.getStreamsWithTest(test) : undefined;
    const onFilterChange = gridHost ? (id: string, filters: string[]) => {
        phaseFiltersContext.setFilters(id, filters);
        phaseFiltersContext.forceRefresh();
    } : undefined;
    const onDismiss = () => {
        handler.removeSearchParam(ISSUE_PARAM);
        handler.removeSearchParam(ENV_PARAM);
        handler.removeSearchParam(ENV_STREAM_PARAM);
        handler.removeSearchParam(ISSUES_PARAM);
    };
    const onSelectedIssueChange = (key?: string) => key ? handler.setSearchParam(ISSUE_PARAM, key, true) : handler.removeSearchParam(ISSUE_PARAM, true);
    const loading = queryLoading || subQueryLoading || testDataQueryLoading || sessionPending;

    // searchUpdated is only read to subscribe
    void searchUpdated;

    return <TestIssuesModal handler={handler} title={test?.name ?? testId} status={status} loading={loading}
        noDataText={`No results for this test in ${projectStore.streamById(streamId ?? '')?.fullname ?? streamId}`}
        streams={streams} selectedStream={handler.stream} onStreamChange={(s) => handler.selectStream(s)}
        focus={focus} selectedIssueKey={issueKey} onSelectedIssueChange={onSelectedIssueChange}
        onDismiss={onDismiss} onFilterChange={onFilterChange} />;
});
