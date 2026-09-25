// Copyright Epic Games, Inc. All Rights Reserved.

import { IconButton, Modal, Stack, Text } from "@fluentui/react";
import React, { useCallback, useEffect, useRef, useState } from "react";
import { TestDataHandler, TestMetaStatus } from "./testData";
import { TestIssueType } from "./testIssue";
import { userNavData } from "./testAutomationCommon";
import { TestIssueContext, IssueNavInfo, issueNavInfoKey } from "./testAutomationIssueContext";
import { TestIssuesView, NavigateToIssueFn } from "./testAutomationIssueList";
import { TestIssueDetailsPanel } from "./testAutomationIssueDetails";
import { getHordeTheme } from "horde/styles/theme";
import { useWindowSize } from "horde/base/utilities/hooks";

const defaultDetailsHeightRatio = 0.6;
const minDetailsHeight = 200;
const minListHeight = 200;
const issueDetailsHeightKey = 'issueDetailsHeight';

export const TestIssuesSplitPanel: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, sessionId?: string, heightStorageKey: string, onDismiss?: () => void, onFilterChange?: (testId: string, filters: string[]) => void }> = ({ handler, status, sessionId, heightStorageKey, onDismiss, onFilterChange }) => {
    // each embedding context (modal, pivot tab, ...) persists its own pane height
    const detailsHeightStorageKey = `${issueDetailsHeightKey}-${heightStorageKey}`;
    const [selectedState, setSelectedState] = useState<{issue?: TestIssueType, context?: TestIssueContext}>({});
    const selectedStateRef = useRef(selectedState);
    // navigate exposed by the list view, used by the detail panel to select/open a related issue
    const navigateRef = useRef<NavigateToIssueFn>();
    const { height: windowHeight } = useWindowSize();
    const [detailsHeight, setDetailsHeight] = useState<number>(() => {
        const savedHeight = userNavData.getData(detailsHeightStorageKey) as number | undefined;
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
                const info = (userNavData.getData(issueNavInfoKey) as IssueNavInfo | undefined) ?? {};
                userNavData.setData(issueNavInfoKey, { ...info, issueKey: selectedStateRef.current.issue.key });
            }
            // save user's details pane height over to the next mount
            userNavData.setData(detailsHeightStorageKey, detailsHeightRef.current);
        }
    }, []);

    // deselecting stops any active drag too, so a background poll dismissing the issue can't leave a drag hanging
    const dismissSelection = useCallback(() => {
        stopDragRef.current?.();
        setSelectedState({});
    }, []);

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
                    <TestIssuesView status={status} sessionId={sessionId} handler={handler} onFilterChange={onFilterChange} onDismiss={onDismiss}
                        navigateRef={navigateRef}
                        onSelect={(issue?: TestIssueType, context?: TestIssueContext, force?: boolean) => {
                            setSelectedState((current) => {
                                if (!force && current.issue === issue) return {};
                                if (issue && !context) console.error("Test Issue Context was not specified!");
                                return {issue: issue, context: context ?? current.context};
                            });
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

export const TestIssuesModal: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, sessionId?: string, onDismiss: () => void, onFilterChange: (testId: string, filters: string[]) => void }> = ({ handler, status, sessionId, onDismiss, onFilterChange }) => {
    const title = status.test.name;
    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 4, width: 'calc(100vw - 300px)', hasBeenOpened: false, top: "80px" } }} onDismiss={() => onDismiss()} >
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack><Text style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>Test Issues - {title}</Text></Stack>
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
                    <TestIssuesSplitPanel status={status} sessionId={sessionId} handler={handler} onFilterChange={onFilterChange} onDismiss={onDismiss} heightStorageKey="modal"/>
                </Stack>
            </Stack>
        </Modal>
}
