// Copyright Epic Games, Inc. All Rights Reserved.

import { IconButton, Modal, Stack, Text } from "@fluentui/react";
import React, { useEffect, useRef, useState } from "react";
import { TestDataHandler, TestMetaStatus } from "./testData";
import { TestIssueType } from "./testIssue";
import { userNavData } from "./testAutomationCommon";
import { TestIssueContext, IssueNavInfo, issueNavInfoKey } from "./testAutomationIssueContext";
import { TestIssuesView, NavigateToIssueFn } from "./testAutomationIssueList";
import { TestIssueDetailsPanel } from "./testAutomationIssueDetails";

export const TestIssuesSplitPanel: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, sessionId?: string, onDismiss?: () => void, onFilterChange?: (testId: string, filters: string[]) => void }> = ({ handler, status, sessionId, onDismiss, onFilterChange }) => {
    const [selectedState, setSelectedState] = useState<{issue?: TestIssueType, context?: TestIssueContext}>({});
    const selectedStateRef = useRef(selectedState);
    // navigate exposed by the list view, used by the detail panel to select/open a related issue
    const navigateRef = useRef<NavigateToIssueFn>();

    // keep ref in sync with latest state
    useEffect(() => {
        selectedStateRef.current = selectedState;
    }, [selectedState]);

    useEffect(() => {
        // on unmount
        return () => {
            if (selectedStateRef.current.issue) {
                // save the selected issue to focus when the component is mounted again
                const info = (userNavData.getData(issueNavInfoKey) as IssueNavInfo | undefined) ?? {};
                userNavData.setData(issueNavInfoKey, { ...info, issueKey: selectedStateRef.current.issue.key });
            }
        }
    }, []);

    return <Stack grow style={{height: '100%', minHeight: 0}}>
                <Stack grow style={{minHeight: 0}}>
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
                <Stack style={!!selectedState.issue ? { height: '60%', marginTop: 6 } : undefined}>
                    { !!selectedState.issue && !!selectedState.context &&
                        <TestIssueDetailsPanel issue={selectedState.issue} statusContext={selectedState.context}
                            onDismiss={() => setSelectedState({})}
                            onIssueChange={(issue) => setSelectedState({ issue: issue, context: selectedState.context })}
                            onIssueSelect={(issues, context, force) => navigateRef.current?.(issues, context, force)}
                        />
                    }
                </Stack>
            </Stack>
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
                    <TestIssuesSplitPanel status={status} sessionId={sessionId} handler={handler} onFilterChange={onFilterChange} onDismiss={onDismiss}/>
                </Stack>
            </Stack>
        </Modal>
}
