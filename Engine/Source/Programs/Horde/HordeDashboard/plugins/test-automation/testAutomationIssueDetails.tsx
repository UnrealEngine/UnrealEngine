// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { CommandBar, CommandBarButton, DefaultButton, FontIcon, HoverCard, HoverCardType, ICommandBarItemProps, IconButton, IContextualMenuItem, IPlainCardProps, Label, Link, MessageBar, MessageBarType, mergeStyles, Modal, PrimaryButton, Spinner, SpinnerSize, Stack, Text, TextField, DirectionalHint } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { useNavigate } from "react-router-dom";
import { MetadataRef, TestPhaseRef, TestPhaseStatus } from "./testData";
import { TestIssue, TestIssueProxy, TestIssueType, testIssueHandler } from "./testIssue";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { DomainNameColors, EditableTextField, getPhaseOutcomeColor, getPhaseOutcomeRate, getStatusColors, TestPhaseOutcomeResult, PlatformTags } from "./testAutomationCommon";
import { projectStore } from "horde/backend/ProjectStore";
import { getHordeStyling } from "horde/styles/Styles";
import { TestPhaseOutcome } from "./api";
import { PhaseEventsPane } from "./testAutomationEvents";
import { JobContext } from "./phaseCompare";
import { ChangeButton } from "horde/components/ChangeButton";
import { getHordeTheme } from "horde/styles/theme";
import { TestIssueContext, issueStyles, getCustomClasses, sectionTitleBackground, sectionTitleEdge } from "./testAutomationIssueContext";
import { getPhaseViewUrl, handleLinkClick } from "./testAutomationLinks";
import { ConfirmChangeIssueModal, AssociateExternalIssueModal, NavigateToIssueFn, TestIssueStatus, TestIssueDisplayName, TestIssueDisplayNameSimple, TestIssueSummary, TestIssueRelatedHint } from "./testAutomationIssueList";

const TestIssueDetails: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onIssueChange?: (issue?: TestIssueType) => void }> = observer(({ issue, statusContext, onIssueChange }) => {
    const [externalAssociationShown, setExternalAssociationShown] = useState<boolean>(false);
    const [confirmDisbandShown, setConfirmDisbandShown] = useState<boolean>(false);
    const [confirmRemoveExternalShown, setConfirmRemoveExternalShown] = useState<boolean>(false);
    const [editingFields, setEditingFields] = useState<number>(0);
    const [pendingCommits, setPendingCommits] = useState<number>(0);
    const [saveError, setSaveError] = useState<string | undefined>();
    const [notice, setNotice] = useState<string | undefined>();

    useEffect(() => {
        if (statusContext.isKnownIssuesLoaded && !issue.isProxy && issue.summary === undefined) {
            statusContext.fetchErrorSummary(issue).then((message) => {
                if (message) {
                    issue.summary = message;
                    issue.setUpdated();
                }
            });
        }
    }, [statusContext, statusContext.updated, issue]);

    // the fields remount closed on an updated bump without reporting it
    useEffect(() => {
        setEditingFields(0);
    }, [issue, issue.updated]);

    // clamped, a close reported after the reset above would strand the count below zero and never hold again
    const onFieldEditingChange = useCallback((editing: boolean) => {
        setEditingFields(count => Math.max(0, count + (editing? 1 : -1)));
    }, []);

    // hold while the user owns the issue, onChange fires before editing off so the counts overlap
    const holdRefresh = editingFields > 0 || pendingCommits > 0
        || externalAssociationShown || confirmDisbandShown || confirmRemoveExternalShown;
    useEffect(() => {
        if (!holdRefresh) return;
        statusContext.pauseRefresh();
        return () => statusContext.resumeRefresh();
    }, [statusContext, holdRefresh]);

    // report a rejection and keep the staged edit for a retry, commit resolves false more often than it throws
    const commitIssue = useCallback((apply: () => void, whatFailed: string) => {
        apply();
        setSaveError(undefined);
        setPendingCommits(count => count + 1);
        return issue.commit()
            .then(saved => {
                if (!saved) setSaveError(`Failed to ${whatFailed}. The change is kept locally, retry to save it.`);
            })
            .catch(reason => setSaveError(`Failed to ${whatFailed}: ${reason}. The change is kept locally, retry to save it.`))
            .finally(() => setPendingCommits(count => count - 1));
    }, [issue]);

    statusContext.subscribeUpdate();

    const theme = getHordeTheme();
    const customClasses = getCustomClasses();

    const statusList: IContextualMenuItem[] = [
        {
            key: 'ack',
            iconProps: { iconName: "IssueNew" },
            text: "Acknowledge",
            style: { height: 25 },
            onClick: () => {
                setNotice(undefined);
                setSaveError(undefined);
                statusContext.acknowledgeIssue(issue as TestIssue, (_, message) => setNotice(message))
                    .then(issue => onIssueChange?.(issue))
                    // the clash query can reject, unlike a post
                    .catch(reason => setSaveError(`Failed to acknowledge the issue: ${reason}.`))
            },
            disabled: issue.isProxy || statusContext.refreshing
        },
        {
            key: 'disband',
            iconProps: { iconName: "RecycleBin" },
            text: "Disband",
            style: { height: 25 },
            onClick: () => { setConfirmDisbandShown(true) },
            disabled: !issue.isProxy || statusContext.refreshing
        },
    ];

    const statusItems: ICommandBarItemProps[] = [
        {
            key: 'status_items',
            text: "",
            style: { height: 19 },
            iconProps: { iconName: "Pulse" },
            subMenuProps: {
                items: statusList
            }
        }
    ];

    const externalList: IContextualMenuItem[] = [];

    if (dashboard.externalIssueService) {

        if (issue.externalIssueKey) {
            externalList.push({
                key: 'external_issue_view',
                text: `View Issue`,
                iconProps: { iconName: "Share" },
                href: `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}`,
                target: "_blank",
                style: { color: "unset", height: 25 }
            });
            externalList.push({
                key: 'external_issue_remove',
                iconProps: { iconName: "Delete" },
                text: `Remove`,
                style: { height: 25 },
                onClick: () => { setConfirmRemoveExternalShown(true) }
            })
        }

        externalList.push({
            key: 'external_issue_associate',
            iconProps: { iconName: "Link" },
            text: `Associate/Create Issue`,
            style: { height: 25 },
            onClick: () => { setExternalAssociationShown(true) }
        })

    };

    const externalItems: ICommandBarItemProps[] = [
        {
            key: 'external_items',
            text: dashboard.externalIssueService?.name ?? "???",
            style: { height: 19, fontSize: 11 },
            iconProps: { iconName: "Tag" },
            subMenuProps: {
                items: externalList
            }
        }
    ];

    return <Stack verticalFill>
            <Stack verticalAlign="start" verticalFill>
                {externalAssociationShown &&
                    <AssociateExternalIssueModal
                        issue={issue}
                        statusContext={statusContext}
                        onClose={() => { setExternalAssociationShown(false) }}
                        onAcknowledge={(issue) => onIssueChange?.(issue)}
                    />
                }
                {confirmDisbandShown &&
                    <ConfirmChangeIssueModal
                        title='Disband Issue'
                        text='Are you sure you want to disband this issue?'
                        textButton="Disband"
                        onClick={() => statusContext.disbandIssue(issue)}
                        onClose={() => setConfirmDisbandShown(false)}
                    />
                }
                {confirmRemoveExternalShown &&
                    <ConfirmChangeIssueModal
                        title={`Remove ${dashboard.externalIssueService?.name ?? "???"}`}
                        text='Are you sure you want to remove this association?'
                        textButton="Remove"
                        onClick={() => commitIssue(() => { issue.externalIssueKey = undefined }, "remove the association")}
                        onClose={() => setConfirmRemoveExternalShown(false)}
                    />
                }
                <Stack grow={0} style={{marginTop: 5, paddingBottom: 3, borderBottom: `1px solid ${theme.palette.neutralLight}`}} horizontal tokens={{childrenGap: 10}} verticalAlign="center">
                    <Stack horizontal tokens={{childrenGap: 4}}>
                        <Stack style={{minWidth: 60}}>
                            <TestIssueStatus issue={issue} statusContext={statusContext}/>
                        </Stack>
                        <CommandBar styles={{ root: { height: 19, padding: 0, backgroundColor: "unset" } }}
                            className={customClasses.actionBarAlt}
                            items={statusItems}
                            key={`s-${issue.key}-${issue.id}`}
                            onReduceData={() => undefined} />
                    </Stack>
                    <Stack horizontal tokens={{childrenGap: 10}} style={{ minWidth: 0 }}>
                        <Stack style={{ height: 19, minWidth: 0 }}>
                            <TestIssueDisplayName issue={issue} statusContext={statusContext} isAlt/>
                        </Stack>
                        {!!externalItems.length &&
                            <CommandBar styles={{ root: { height: 19, padding: 0, backgroundColor: "unset" } }}
                                className={customClasses.actionBarAlt}
                                key={`s-${issue.key}-${issue.updated}`}
                                items={externalItems}
                                onReduceData={() => undefined} />
                        }
                    </Stack>
                    <Stack horizontal tokens={{childrenGap: 4}}>
                        {issue.isProxy && !!issue.id &&
                            <Link style={{paddingLeft: 3, paddingTop: 3}} href={`/test-automation/issue/${issue.id}`} target="_blank" title="Open issue history">
                                <FontIcon iconName="TimeEntry" style={{cursor: 'pointer', fontSize: 14}}/>
                            </Link>
                        }
                    </Stack>
                </Stack>
                {!!notice &&
                    <MessageBar messageBarType={MessageBarType.warning} isMultiline={true} onDismiss={() => setNotice(undefined)}>
                        {notice}
                    </MessageBar>
                }
                {!!saveError &&
                    <MessageBar messageBarType={MessageBarType.error} isMultiline={false} onDismiss={() => setSaveError(undefined)}>
                        {saveError}
                    </MessageBar>
                }
                <Stack style={{ overflow: 'hidden'}} grow={1} verticalFill>
                    <EditableTextField
                        key={`s-${issue.key}-${issue.updated}`}
                        label="Summary"
                        text={issue.summary}
                        onChange={(value) => commitIssue(() => { issue.summary = value }, "save the summary")}
                        onEditingChange={onFieldEditingChange}
                        placeholder="add a summary"
                        disableMarkdown={true}
                    />
                </Stack>
            </Stack>
            <EditableTextField
                key={`n-${issue.key}-${issue.updated}`}
                label="Notes"
                text={issue.notes}
                onChange={(value) => commitIssue(() => { issue.notes = value }, "save the notes")}
                onEditingChange={onFieldEditingChange}
                placeholder="add notes"
                multiline={true}
                style={{marginLeft: 5}}
            />
        </Stack>
});

const horizontalScrollTrackClass = mergeStyles({
    overflowX: 'auto',
    overflowY: 'hidden',
    whiteSpace: 'nowrap',
    scrollbarWidth: 'none',
    selectors: {
        '&::-webkit-scrollbar': { display: 'none' }
    }
});

const HorizontalScrollStack: React.FC<{ minWidth?: number, children: React.ReactNode }> = ({ minWidth, children }) => {
    const scrollRef = useRef<HTMLDivElement>(null);
    const [atStart, setAtStart] = useState(true);
    const [atEnd, setAtEnd] = useState(true);
    const scrollBy = (delta: number) => scrollRef.current?.scrollBy({ left: delta, behavior: 'smooth' });
    const holdRef = useRef<{ timer?: number, frame?: number, active: boolean }>({ active: false });

    const stopHold = useCallback(() => {
        const hold = holdRef.current;
        window.clearTimeout(hold.timer);
        if (hold.frame !== undefined) window.cancelAnimationFrame(hold.frame);
        hold.timer = hold.frame = undefined;
    }, []);

    // a quick press scrolls one step on click, holding past the delay scrolls continuously
    const startHold = useCallback((direction: number) => {
        stopHold();
        const hold = holdRef.current;
        hold.active = false;
        hold.timer = window.setTimeout(() => {
            hold.active = true;
            let last = performance.now();
            const step = (now: number) => {
                const el = scrollRef.current;
                if (!el) return;
                el.scrollLeft += direction * (now - last) * 0.8;
                last = now;
                const atLimit = direction < 0 ? el.scrollLeft <= 0 : el.scrollLeft >= el.scrollWidth - el.clientWidth;
                hold.frame = atLimit ? undefined : window.requestAnimationFrame(step);
            };
            hold.frame = window.requestAnimationFrame(step);
        }, 150);
    }, [stopHold]);

    const holdProps = (direction: number) => ({
        onPointerDown: () => startHold(direction),
        onPointerUp: stopHold,
        onPointerLeave: stopHold,
        onPointerCancel: stopHold,
        onClick: () => {
            // the release after a hold must not add a step
            if (holdRef.current.active) { holdRef.current.active = false; return; }
            scrollBy(direction * 200);
        }
    });

    useEffect(() => stopHold, [stopHold]);

    const updateEdges = useCallback(() => {
        const el = scrollRef.current;
        if (!el) return;
        // 1px tolerance to absorb sub-pixel rounding.
        setAtStart(el.scrollLeft <= 1);
        setAtEnd(el.scrollLeft >= el.scrollWidth - el.clientWidth - 1);
    }, []);

    // Create the observer once; `children` identity changes every render, so keying the observer on it
    // would needlessly tear it down and rebuild it each render.
    useEffect(() => {
        const el = scrollRef.current;
        if (!el || typeof ResizeObserver === 'undefined') return;
        const observer = new ResizeObserver(() => updateEdges());
        observer.observe(el);
        return () => observer.disconnect();
    }, [updateEdges]);

    // Re-evaluate edges when the item count changes: content width can change without the container resizing.
    const childCount = React.Children.count(children);
    useEffect(() => {
        updateEdges();
    }, [updateEdges, childCount]);

    // The fade must end on an opaque color to be visible over the chips; the bar keeps its translucent tint.
    const edgeColor = sectionTitleEdge();
    const fadeColor = sectionTitleBackground();
    return (
        <Stack horizontal verticalAlign="center"
            style={{ position: 'relative', minWidth: minWidth, padding: 2, borderRadius: 4, marginBottom: 4, backgroundColor: fadeColor }}>
            <IconButton
                iconProps={{ iconName: 'ChevronLeft', styles: { root: { fontSize: 12 } } }}
                disabled={atStart} {...holdProps(-1)}
                styles={{ root: { zIndex: 2, width: 20, height: 'auto', alignSelf: 'stretch', borderRadius: 10 }, rootDisabled: { backgroundColor: 'transparent' } }}
            />
            <Stack.Item grow style={{ position: 'relative', overflow: 'hidden', minWidth: 0, margin: '2px 0' }}>
                {!atStart && <div style={{ position: 'absolute', left: 0, top: 0, bottom: 0, width: 28, pointerEvents: 'none', zIndex: 1, background: `linear-gradient(to right, ${edgeColor}, transparent)` }} />}
                <div ref={scrollRef} className={horizontalScrollTrackClass} onScroll={updateEdges}>
                    <div style={{ display: 'flex', gap: 5, width: 'max-content', alignItems: 'center' }}>
                        {children}
                    </div>
                </div>
                {!atEnd && <div style={{ position: 'absolute', right: 0, top: 0, bottom: 0, width: 28, pointerEvents: 'none', zIndex: 1, background: `linear-gradient(to left, ${edgeColor}, transparent)` }} />}
            </Stack.Item>
            <IconButton
                iconProps={{ iconName: 'ChevronRight', styles: { root: { fontSize: 12 } } }}
                disabled={atEnd} {...holdProps(1)}
                styles={{ root: { zIndex: 2, width: 20, height: 'auto', alignSelf: 'stretch', borderRadius: 10 }, rootDisabled: { backgroundColor: 'transparent' } }}
            />
        </Stack>
    );
};

// Group phase results by phase key, sort groups by key and each group by platform.
const groupAndSortPhases = (results: TestPhaseStatus[]): TestPhaseStatus[][] => {
    const byPhaseKey = results.reduce((map, phase) => {
        const key = phase.key;
        const list = map.get(key) ?? [];
        list.push(phase);
        map.set(key, list);
        return map;
    }, new Map<string, TestPhaseStatus[]>());
    return byPhaseKey.entries()
        .map(([key, list]) => ({key: key, list: list})).toArray()
        .sort((a, b) => a.key.localeCompare(b.key))
        .map(i => i.list.sort((a, b) => {
            const aKey = a.testMetadata?.getValue('Platform') ?? a.testMetadata?.getValues().findLast(() => true) ?? "";
            const bKey = b.testMetadata?.getValue('Platform') ?? b.testMetadata?.getValues().findLast(() => true) ?? "";
            return aKey.localeCompare(bKey);
        }));
};

const TestIssuePhaseResults: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onIssueSelect?: NavigateToIssueFn }> = observer(({ issue, statusContext, onIssueSelect }) => {
    const [phaseGroups, setPhaseGroups] = useState<TestPhaseStatus[][] | undefined>();
    const [missingPhases, setMissingPhases] = useState<TestPhaseRef[] | undefined>();
    const [confirmForkingShown, setConfirmForkingShown] = useState<TestPhaseStatus | undefined>(undefined);
    const [changeState, setChangeState] = useState<{submitting?: boolean, error?: string}>({});
    const [confirmUnlinkFingerprint, setConfirmUnlinkFingerprint] = useState<string | undefined>();
    const [selectedFingerprints, setSelectedFingerprints] = useState<string[]>([]);

    useEffect(() => {
        let cancelled = false;
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            statusContext.findAllPhaseStatus(issue)
                .then((results) => {
                    if (cancelled) return;
                    const groups = groupAndSortPhases(results);
                    setPhaseGroups(groups);
                    const expectedPhaseRefs = statusContext.getExpectedPhaseRefs(issue);
                    const missingPhases = expectedPhaseRefs.filter(ref => !groups?.some(g => g.at(0)?.key === ref.key));
                    setMissingPhases(missingPhases);
                    const streams = [statusContext.stream!, ...statusContext.getAllOtherMainStreams()];
                    testIssueHandler.queryLatestOutcomes(streams, missingPhases);
                });
        }
        return () => { cancelled = true; }
    }, [issue, issue.errorFingerprints.join(), issue.phases?.map(p => p.phaseId).join(), statusContext, testIssueHandler.queryPhaseOutcomesLoading]);

    // worst outcomes first, successes last
    const sortedMissingPhases = useMemo(() => missingPhases
        ?.map(phase => ({ phase, rate: getPhaseOutcomeRate(statusContext.getWorstPhaseOutcome([phase.id], statusContext.stream).outcome) }))
        .sort((a, b) => b.rate - a.rate || a.phase.name.localeCompare(b.phase.name))
        .map(entry => entry.phase),
        [missingPhases, statusContext, testIssueHandler.queryPhaseOutcomesLoading, testIssueHandler.outcomesArrived]);

    useEffect(() => {
        setSelectedFingerprints(issue.errorFingerprints.slice(0));
    }, [issue.errorFingerprints.join()]);

    // hold the pulse while fork or unlink settle
    const editShown = !!confirmForkingShown || !!confirmUnlinkFingerprint || !!changeState.submitting;
    useEffect(() => {
        if (!editShown) return;
        statusContext.pauseRefresh();
        return () => statusContext.resumeRefresh();
    }, [statusContext, editShown]);

    issue.subscribeUpdated();
    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    statusContext.subscribeUpdate();

    const onForkingIssue = useCallback(async (phase: TestPhaseStatus) => {
        changeState.error = undefined;
        changeState.submitting = false;

        if (!phase.test || !phase.phaseRef) {
            console.error(`Missing test or phase reference in phase ${phase.key}`);
            return;
        }

        const fingerprints = new Set(phaseGroups?.find(group => group.some(status => status === phase))?.map(status => status.errorFingerprint!));
        const phaseId = phase.phaseRef.id;

        if (!fingerprints.size) {
            console.error(`Could not find any error fingerprint for matching phase`);
            return;
        }

        const phaseRef = { testId: phase.test.id, phaseId: phase.phaseRef.id };

        if (!issue.phases
            || (issue.errorFingerprints.length === 1 && issue.phases.length < 2)) {
            console.error("`Not enough information to differentiate phase results");
            return;
        }

        const newIssue = new TestIssue(Array.from(fingerprints));
        newIssue.phases = [phaseRef];

        try {
            const message = await statusContext.fetchErrorSummary(newIssue);
            if (message) newIssue.summary = message;
        } catch(reason) {
            // not mandatory
            console.debug(`Failed to fetch error summary: ${reason}`);
        }

        changeState.submitting = true;
        setChangeState({...changeState});
        const newProxy = await statusContext.acknowledgeIssue(newIssue);
        if (!!newProxy) {
            try {
                issue.errorFingerprints = issue.errorFingerprints.filter(f =>
                    !fingerprints.has(f)
                    || phaseGroups!.some(group => group.some(status => status.phaseRef?.id !== phaseId && status.errorFingerprint === f))
                );
                issue.phases = issue.phases.filter(p => p.phaseId !== phaseId);
                if (!await issue.commit()) {
                    if (issue.isProxy) {
                        (issue as TestIssueProxy).revert();
                    }
                    await statusContext.disbandIssue(newProxy);
                    changeState.error = "Failed to commit update to source issue. Changes reverted.";
                }
            } catch(reason) {
                if (issue.isProxy) {
                    (issue as TestIssueProxy).revert();
                }
                await statusContext.disbandIssue(newProxy);
                changeState.error = String(reason);
            }
        } else {
            changeState.error = "Failed to create forked issue.";
        }
        changeState.submitting = false;
        setChangeState({...changeState});

    },[issue, phaseGroups]);

    let count = 0;
    const focusedKey = phaseGroups?.find(g => g.some(p => statusContext.isFocusedPhase(p)))?.[0]?.key;

    return <Stack style={{ overflow: 'hidden' }}>
                {!!confirmForkingShown &&
                    <ConfirmChangeIssueModal
                        title={`Fork Issue for this phase`}
                        text='Are you sure you want to fork this issue for this phase?'
                        textButton="Fork"
                        onClick={() => {
                            return onForkingIssue(confirmForkingShown).then(() => { setConfirmForkingShown(undefined) });
                        }}
                        onClose={() => setConfirmForkingShown(undefined)}
                    />
                }
                {!!confirmUnlinkFingerprint &&
                    <ConfirmChangeIssueModal
                        title={`Unlink fingerprint !${confirmUnlinkFingerprint}`}
                        text='Are you sure you want to unlink this fingerprint?'
                        textButton="Unlink"
                        onClick={() => {
                            const fingerprint = confirmUnlinkFingerprint
                            issue.errorFingerprints = issue.errorFingerprints.filter(f => f !== fingerprint);
                            return issue.commit().then((saved) => {
                                if (!saved) {
                                    // kept staged for a retry
                                    changeState.error = `Failed to unlink fingerprint !${fingerprint}. The change is kept locally, retry to save it.`;
                                    setChangeState({...changeState});
                                    return;
                                }
                                if (statusContext.errorFingerprints.has(fingerprint)) {
                                    statusContext.updateUnAcknowledgeIssues()
                                }
                            });
                        }}
                        onClose={() => setConfirmUnlinkFingerprint(undefined)}
                    />
                }
                <Stack><Label>Fingerprints:</Label></Stack>
                <HorizontalScrollStack minWidth={600}>
                    {
                        issue.errorFingerprints.map(fingerprint =>
                            <TestIssueFingerprint key={`f-${fingerprint}`} issue={issue} statusContext={statusContext}
                                fingerprint={fingerprint} highlighted={selectedFingerprints.some(f => f === fingerprint)}
                                onClick={(item) => setSelectedFingerprints((current) => current.some(f => f === item) ? current.filter(f => f !== item) : current.concat([item]))}
                                onUnlink={issue.errorFingerprints.length > 1? (item) => setConfirmUnlinkFingerprint(item) : undefined}
                            />
                        )
                    }
                </HorizontalScrollStack>
                { !!changeState.error &&
                    <MessageBar
                        messageBarType={MessageBarType.error}
                        onDismiss={() => setChangeState({})}
                        isMultiline={false}> {changeState.error} </MessageBar>
                }
                { !phaseGroups &&
                    <Stack className="expanded" style={{padding: 5}} horizontalAlign="start"><Spinner size={SpinnerSize.small} /></Stack>
                }
                { !!phaseGroups &&
                    <Stack
                        style={{ margin: '0px 4px 0px 0px', padding: '8px 4px 10px 4px', overflowY: 'auto' }}
                        key={`g-${selectedFingerprints.length}`}
                        tokens={{childrenGap: 5}} className="expanded">
                        {
                            phaseGroups.map(phases => {
                                const filteredPhases = phases.filter(p => selectedFingerprints.some(f => f === p.errorFingerprint));
                                const firstPhase = filteredPhases.at(0);
                                if (!firstPhase) return null;
                                const canFork = issue.phases!.length > 1;
                                return <PhaseResultDetails
                                            key={`p-${firstPhase.key}-${phases.length}`}
                                            issue={issue}
                                            phases={filteredPhases}
                                            context={statusContext}
                                            expanded={focusedKey ? firstPhase.key === focusedKey : !(count++)}
                                            onClick={(phase) => statusContext.openPhaseView(phase)}
                                            onFork={canFork? (phase) => setConfirmForkingShown(phase) : undefined}
                                        />
                            })
                        }
                        { !!sortedMissingPhases?.length &&
                            <Stack tokens={{childrenGap: 4}}>
                                <Text>Phases not reproducing the expected outcome:</Text>
                                <Stack style={{paddingLeft: 19}} tokens={{childrenGap: 5}}>
                                    { sortedMissingPhases.map(phase => <MissingPhaseDetails key={`ep-${phase.id}`} phase={phase} issue={issue} context={statusContext} onIssueSelect={onIssueSelect}/>) }
                                </Stack>
                            </Stack>
                        }
                    </Stack>
                }
            </Stack>
});

const MissingPhaseDetails: React.FC<{phase: TestPhaseRef, issue: TestIssueType, context: TestIssueContext, onIssueSelect?: NavigateToIssueFn}> = observer(({phase, issue, context, onIssueSelect}) => {
    const [worst, setWorst] = useState<TestPhaseOutcomeResult>(new TestPhaseOutcomeResult());
    const worstState = worst.outcome;

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();

    useEffect(() => {
        setWorst(context.getWorstPhaseOutcome([phase.id], context.stream));
    }, [context, phase, testIssueHandler.queryPhaseOutcomesLoading]);

    const name = phase.name;
    const iconColor = useMemo(() => getPhaseOutcomeColor(worstState), [worstState]);
    return <Stack
            style={{...issueStyles.phaseTag}}
            horizontal horizontalAlign="start" verticalAlign="center" tokens={{childrenGap: 5}}
        >
            <Stack style={{ marginRight: 2, borderRadius: 3, background: testIssueHandler.queryPhaseOutcomesLoading? undefined : iconColor }}>
                { testIssueHandler.queryPhaseOutcomesLoading && <Spinner size={SpinnerSize.xSmall} /> }
                { !testIssueHandler.queryPhaseOutcomesLoading &&
                    <FontIcon style={{ fontSize: 14, color: iconColor, cursor: 'default', userSelect: 'none' }} iconName={"SquareShapeSolid"} title={worstState}/>
                }
            </Stack>
            <Text
                style={{maxWidth: 'calc(100vw - 500px)', fontSize: 12, fontWeight: 800, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right' }}
                title={name}>{name}</Text>
            <Stack grow horizontal horizontalAlign="end" verticalAlign="center">
                { !testIssueHandler.queryPhaseOutcomesLoading && <PlatformTags metadata={worst.metadata} /> }
                { (worstState === TestPhaseOutcome.Failed || worstState === TestPhaseOutcome.Interrupted) &&
                    <TestIssueRelatedHint issue={issue} statusContext={context} onSelect={onIssueSelect} />
                }
                { context.hasOnFilterChangeCallback &&
                    <Link style={{position: 'relative', cursor: 'pointer'}}
                        title="Filter phase"
                        onClick={() => {
                            context.triggerOnFilterChangeCallback(context.testStatus.test.id, [`@${name}`]);
                            context.triggerOnDismissCallback();
                        }}
                    ><FontIcon iconName="Filter" style={{fontSize: 14, paddingLeft: 6}}/></Link>
                }
            </Stack>
        </Stack>
})

const StreamPhaseSelector: React.FC<{streamId?: string, selected: TestPhaseStatus, phases: TestPhaseStatus[], isSelectedStream?: boolean, context: TestIssueContext, onSelectPhase?: (phase: TestPhaseStatus) => void }> = observer(({streamId, selected, phases, isSelectedStream, context, onSelectPhase}) => {
    const commonKeys = useMemo(() => MetadataRef.identifyCommonKeys(phases.map(p => p.testMetadata).filter(m => !!m)), [phases]);
    const isSamePlatform = useMemo(() => !!commonKeys?.includes('Platform'), [commonKeys]);
    const byStreamId = useMemo(() => phases.reduce((map, phase) => {
        const streamId = phase.testSession?.streamId;
        if (!streamId) return map;
        const list = map.get(streamId) ?? [];
        list.push(phase);
        map.set(streamId, list);
        return map;
    }, new Map<string, TestPhaseStatus[]>()), [phases]);

    const theme = getHordeTheme();
    const streamName = projectStore.streamById(streamId)?.name ?? streamId;

    if (!streamId) {
        return (context.queryLoading || context.subQueryLoading)
            ? <Stack horizontal verticalAlign="center" style={{paddingLeft: 10}} tokens={{childrenGap: 8}}><Spinner size={SpinnerSize.small} /></Stack>
            : null;
    }

    return <Stack horizontal verticalAlign="center" style={isSelectedStream? issueStyles.selectGutter : {paddingLeft: 10}} tokens={{childrenGap: 8}}>
            <Stack style={{...issueStyles.linkTagSmall, marginTop: 2, marginBottom: 2, paddingTop: 1, paddingBottom: 1, borderColor: context.projectStreamColors.get(projectStore.streamById(streamId)?.project?.name ?? "")}}>
                <Text style={{fontSize: 12, userSelect: 'none', color: isSelectedStream? theme.palette.neutralDark : theme.palette.neutralSecondary}}>
                    {projectStore.projectByStreamId(streamId)?.name ?? ""}
                    {<span style={{...issueStyles.linkTagSmall, marginLeft: 6, padding: 0, paddingLeft: 3, paddingRight: 3, fontSize:11, whiteSpace: 'nowrap', borderColor: context.projectStreamColors.get(streamName)}}>{streamName}</span>}
                </Text>
            </Stack>
            {
                (byStreamId.get(streamId) ?? []).map((phase, index) => {
                    const isSelected = selected === phase;
                    const color = isSelected? "#035ca1" : (dashboard.darktheme? "#6d6d6d":"#cfcfcf");
                    const meta = phase.testMetadata!;
                    const metaValues = meta.getValuesExcept(commonKeys);
                    const metaValue = !isSamePlatform ?
                            [meta.getValue('Platform'), metaValues.at(-1) !== meta.getValue('Platform')? metaValues.at(-1) : undefined].filter(m => !!m).join(' / ')
                            : metaValues.at(0) || meta.getValues().at(-1);
                    return <Stack key={`m-${index}-${phase.testMetadata!.id}`}
                            onClick={() => onSelectPhase?.(phase)}
                            title={metaValues.join(' / ')}
                            styles={{root: !isSelected? { selectors: { ':hover': { filter: dashboard.darktheme? 'brightness(1.8)' : 'brightness(0.3)' } } } : {}}}
                            style={{...issueStyles.linkTagSmallBottom, cursor: 'pointer', borderLeftColor: color, backgroundColor: isSelected? color: issueStyles.linkTagSmall.backgroundColor}}
                            ><Text style={{whiteSpace: 'nowrap', fontSize: 12, color: isSelected? 'white' : theme.palette.neutralSecondary}}>{metaValue}</Text></Stack>
                })
            }
        </Stack>
})

const PhaseResultDetails: React.FC<{ phases: TestPhaseStatus[], issue: TestIssueType, context: TestIssueContext, expanded?: boolean, onClick?: (phase: TestPhaseStatus) => void, onFork?: (phase: TestPhaseStatus) => void }> = observer(({phases, issue, context, expanded, onClick, onFork}) => {
    const [eventExpanded, setEventExpanded] = useState<boolean>(!!expanded);

    // Apply the expanded prop when it changes, since the focus may resolve after mount.
    useEffect(() => { setEventExpanded(!!expanded); }, [expanded]);
    const [selectedMeta, setSelectedMeta] = useState<TestPhaseStatus>(phases.find(p => context.isFocusedPhase(p)) ?? phases.find(p => p.testSession? p.testSession.streamId === context.stream : true) ?? phases.at(0)!);

    // Re-pick once a query/subquery settles, since phases' streamId may only resolve after loading.
    useEffect(() => {
        // defer it to let other dependencies to have a change to be updated
        requestAnimationFrame(() => {
            setSelectedMeta(phases.find(p => context.isFocusedPhase(p)) ?? phases.find(p => p.testSession? p.testSession.streamId === context.stream : true) ?? phases.at(0)!);
        });
    }, [context.queryLoading, context.subQueryLoading]);

    const jobContext : JobContext | undefined = !!selectedMeta.testSession? {
        job: { id: selectedMeta.testSession.jobId, streamId: selectedMeta.testSession.streamId, change: selectedMeta.testSession.commitOrder },
        step: { id: selectedMeta.testSession.stepId! }
    } : undefined;

    const metas = useMemo(() => phases.map(p => p.testMetadata!), [phases]);
    const metaValues = useMemo(() => Array.from(new Set(metas.map(m =>  m.getValue('Platform') || m.getValues().at(0)))), [metas]);
    const fingerprints = useMemo(() => Array.from(new Set(phases.map(p => p.errorFingerprint!))), [phases]);
    // Sorted so streams of the same project are contiguous (project name, then stream name).
    const streams = (Array.from(new Set(phases.map(p => p.testSession?.streamId))).filter(s => !!s) as string[])
        .sort((a, b) =>
            (projectStore.projectByStreamId(a)?.name ?? "").localeCompare(projectStore.projectByStreamId(b)?.name ?? "")
            || (projectStore.streamById(a)?.name ?? a).localeCompare(projectStore.streamById(b)?.name ?? b));
    // Grouped by project (relies on `streams` already being sorted by project) for the phase header tags.
    const streamsByProject = Array.from(streams.reduce((map, streamId) => {
        const projectName = projectStore.projectByStreamId(streamId)?.name ?? "";
        const list = map.get(projectName) ?? [];
        list.push(streamId);
        map.set(projectName, list);
        return map;
    }, new Map<string, string[]>()));
    const customClasses = getCustomClasses();
    const theme = getHordeTheme();
    const iconColor = getPhaseOutcomeColor(selectedMeta.outcome);
    const plainCardProps: IPlainCardProps = { onRenderPlainCard: () => streams.length > 1? (
            <Stack tokens={{childrenGap: 5}} style={{padding: 13}}>
                {streams.map(stream => (
                    <StreamPhaseSelector key={`s-${stream}`} streamId={stream} selected={selectedMeta} phases={phases} isSelectedStream={selectedMeta.testSession?.streamId === stream} context={context} onSelectPhase={(phase) => setSelectedMeta(phase)}/>
                ))}
            </Stack>
        ) : null };

    return <Stack>
            <Stack
                style={{...issueStyles.phaseTag, cursor: 'pointer'}}
                horizontal horizontalAlign="start" verticalAlign="center" tokens={{childrenGap: 5}}
                onClick={() => setEventExpanded(!eventExpanded)}>
                <Stack style={{ paddingRight: 2 }}>
                    <FontIcon style={{ fontSize: 12 }} iconName={eventExpanded ? "ChevronDown" : "ChevronRight"} />
                </Stack>
                <Stack style={{ marginRight: 2, borderRadius: 3, background: iconColor }} title={`${selectedMeta.outcome} [${fingerprints.map(f => `!${f.slice(0, 2)}`).join(', ')}]`}>
                    <FontIcon style={{ fontSize: 14, color: iconColor }} iconName={"SquareShapeSolid"} />
                </Stack>
                <Text
                    style={{maxWidth: 'calc(100vw - 500px)', cursor: 'text', fontSize: 12, fontWeight: 800, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right' }}
                    title={selectedMeta.name} onClick={(ev) => ev.stopPropagation()}>{selectedMeta.name}</Text>
                    <Stack horizontal grow horizontalAlign="end" style={{ overflow: 'hidden' }} tokens={{childrenGap: 3}}>
                        {streams.length > 0 &&
                            streamsByProject.map(([projectName, projectStreams]) => (
                                <Stack key={`p-${projectName}`} className={mergeStyles(issueStyles.linkTagSmall)}
                                        style={{padding: '2px 1px', borderColor: context.projectStreamColors.get(projectName)}}>
                                            <span style={{fontSize: 11, whiteSpace: 'nowrap'}} className="text">
                                                <span>{projectName}&nbsp;</span>
                                                {projectStreams.map(streamId => {
                                                    const streamName = projectStore.streamById(streamId)?.name ?? streamId;
                                                    return <span key={`s-${streamId}`} style={{...issueStyles.linkTagSmall, padding: '1px 2px', marginLeft: 2, borderColor: context.projectStreamColors.get(streamName)}}>
                                                        {streamName}
                                                    </span>
                                                })}
                                            </span>
                                    </Stack>
                            ))
                        }
                        {!!metaValues &&
                            <Text style={{ userSelect: 'none', textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 200 }}
                                title={metaValues.join(', ')}>{metaValues.join(', ')}</Text>
                        }
                    </Stack>
            </Stack>
            {eventExpanded &&
                <Stack style={{paddingTop: 5, paddingLeft: 10, paddingRight: 10}}>
                    <Stack horizontal tokens={{childrenGap:6}} style={{margin: '1px 0px'}} className={mergeStyles(issueStyles.metaTag)}>
                        <StreamPhaseSelector streamId={selectedMeta.testSession?.streamId} selected={selectedMeta} phases={phases} context={context} onSelectPhase={(phase) => setSelectedMeta(phase)}/>
                        {streams.length > 1 &&
                            <HoverCard plainCardProps={plainCardProps} type={HoverCardType.plain} cardOpenDelay={100} instantOpenOnClick sticky>
                                <FontIcon iconName="BranchMerge" style={{...issueStyles.mergeTag, cursor: 'pointer', userSelect: 'none', fontSize: 13, padding: 4}}/>
                            </HoverCard>
                        }
                    </Stack>
                    <Stack style={{maxHeight: 300, marginLeft: 8, marginTop: 10}}>
                        <Stack horizontal tokens={{childrenGap: 6}}>
                            <Stack horizontal tokens={{childrenGap: 8}} verticalFill verticalAlign="center" disableShrink>
                                <ChangeButton job={jobContext?.job} />
                                {!!jobContext &&
                                    <CommandBarButton
                                        className={customClasses.actionBar}
                                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                                        iconProps={{ iconName: "Assign" }}
                                        onClick={() => { open(`/job/${jobContext.job?.id}?step=${jobContext.step?.id}`, "_blank") }}
                                        text="View Job"
                                    />
                                }
                                {!!onClick &&
                                    <CommandBarButton
                                        className={customClasses.actionBar}
                                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                                        iconProps={{ iconName: "Timeline" }}
                                        href={selectedMeta.testDataId ? getPhaseViewUrl(selectedMeta.testDataId, selectedMeta.key) : undefined}
                                        onClick={(ev) => handleLinkClick(ev, () => onClick(selectedMeta))}
                                        text="History"
                                    />
                                }
                                {!!onFork &&
                                    <CommandBarButton
                                        className={customClasses.actionBar}
                                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                                        iconProps={{ iconName: "BranchFork" }}
                                        onClick={() => { onFork(selectedMeta) }}
                                        text="Fork Issue"
                                    />
                                }
                                <Stack style={{...issueStyles.linkTagSmall}} title="Fingerprint">
                                    <Text style={{fontSize: 9, fontWeight: 600, color: theme.palette.neutralTertiary, cursor: 'default', whiteSpace: 'nowrap', paddingTop: 1}}>!{selectedMeta.errorFingerprint!}</Text>
                                </Stack>
                            </Stack>
                            <Stack horizontal horizontalAlign="end" tokens={{childrenGap: 6}} style={{overflow: 'hidden'}} grow>
                            </Stack>
                        </Stack>
                        <PhaseEventsPane phase={selectedMeta} onEventsLoaded={() => { }}/>
                    </Stack>
                </Stack>
            }
        </Stack>
});

const TestIssueFingerprint: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, fingerprint: string, highlighted?: boolean, onClick?: (string) => void, onUnlink?: (string) => void }> = ({ issue, statusContext, fingerprint, highlighted, onClick, onUnlink }) => {
    const countOccurrences = useMemo(() => statusContext.errorFingerprints.has(fingerprint)
        && statusContext.errorFingerprints.get(fingerprint).values()
            .filter(pid => issue.matchPhase(pid)).toArray().length, [statusContext, fingerprint, issue]);

    return <Stack className={`${mergeStyles(issueStyles.linkTag)} ${highlighted? 'highlighted':''}`}>
                <HoverCard
                    plainCardProps={!!countOccurrences? {
                        onRenderPlainCard: () => <Stack style={{padding: '7px 10px', maxWidth: 500}}>
                                <TestIssueSummary issue={issue} statusContext={statusContext} fingerprints={[fingerprint]}/>
                            </Stack>,
                        directionalHint: DirectionalHint.topLeftEdge,
                        calloutProps: { isBeakVisible: false }
                    }: {onRenderPlainCard:() => null}}
                    type={HoverCardType.plain} cardOpenDelay={800} sticky={false} styles={{host: {width: '100%'}}}>
                    <Text style={{cursor: 'pointer', whiteSpace: 'nowrap', userSelect: 'none', fontSize: 11}} onClick={() => onClick?.(fingerprint)}>
                        !{fingerprint}
                        { !!countOccurrences &&
                            <Link style={{position: 'relative', cursor: 'pointer', userSelect: 'none'}} title="Filter phases">
                                <FontIcon
                                    iconName="Filter"
                                    style={{fontSize: 13, paddingLeft: 6}}
                                    />
                                <Text style={{position: "absolute", right: 0, bottom: 0, fontSize: 8}}>{countOccurrences}</Text>
                            </Link>
                        }
                        { !countOccurrences &&
                            <FontIcon
                                iconName="SearchIssue"
                                style={{cursor: 'default', color: getStatusColors().get(StatusColor.Warnings), fontSize: 12, paddingLeft: 6, userSelect: 'none'}}
                                title="not reproduced in current test"
                                />
                        }
                        { !!onUnlink &&
                            <FontIcon
                                iconName="Cancel"
                                style={{cursor: 'pointer', fontSize: 10, paddingLeft: 6, userSelect: 'none'}}
                                title="Unlink"
                                onClick={(ev) => { onUnlink(fingerprint); ev.stopPropagation() }}/>
                        }
                    </Text>
                </HoverCard>
            </Stack>
}

export const TestIssueDetailsPanel: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onDismiss?: () => void, onIssueChange?: (issue?: TestIssueType) => void, onIssueSelect?: NavigateToIssueFn }> = observer(({ issue, statusContext, onDismiss, onIssueChange, onIssueSelect }) => {
    const theme = getHordeTheme();
    const borderColor = theme.palette.neutralDark;

    useEffect(() => {
        if(issue.isProxy && !issue.id) {
            // invalid issue, probably disbanded issue
            onDismiss?.();
        }
    }, [issue, issue.updated, onDismiss]);

    return <Stack tokens={{childrenGap: 2}} style={{backgroundColor: dashboard.darktheme ? "#0000002d" : "#00000012", height: '100%', borderRadius: 5, borderTop: `2px solid ${borderColor}`}}>
                <Stack horizontal style={{backgroundColor: dashboard.darktheme? "#ffffff1b" : "#0000002d", padding: 4}}>
                    <Stack grow={1} style={{ minWidth: 0 }}><TestIssueDetails key={`d-${issue.key}`} issue={issue} statusContext={statusContext} onIssueChange={onIssueChange} /></Stack>
                    <Stack grow={0} disableShrink>
                        <FontIcon
                            iconName="Cancel"
                            style={{cursor: 'pointer', fontSize: 12, paddingTop: 5}}
                            title="Close"
                            onClick={onDismiss}/>
                    </Stack>
                </Stack>
                <Stack style={{overflow: 'hidden', padding: 4}}>
                    <TestIssuePhaseResults issue={issue} statusContext={statusContext} onIssueSelect={onIssueSelect} key={`i=${issue.key}`}/>
                </Stack>
            </Stack>
});

export const getProjectSeedStreams = (): string[] => {
    return projectStore.projects
        .map(p => p.streams?.find(s => s.name === "Main")?.id ?? p.streams?.at(0)?.id)
        .filter((id): id is string => !!id);
};

const getStreamName = (streamId: string): string => {
    return projectStore.projects.flatMap(p => p.streams ?? []).find(s => s.id === streamId)?.name ?? streamId;
};

// slimmed down AssociateExternalIssueModal without its TestIssueContext needs, for TestIssueDetailsCompact
const AssociateExternalIssueModalCompact: React.FC<{ issue: TestIssueProxy, onClose: () => void }> = ({ issue, onClose }) => {
    const [issueKey, setIssueKey] = useState(issue.externalIssueKey ?? "");
    const [submitting, setSubmitting] = useState(false);
    const [error, setError] = useState<string | undefined>();
    const { hordeClasses } = getHordeStyling();
    const provider = dashboard.externalIssueService?.name;

    const associate = async () => {
        let key = issueKey.trim();
        if (key.toLowerCase().startsWith("http")) {
            try {
                const path = new URL(key).pathname.split("/");
                key = path.length > 1 ? path[path.length - 1] : "";
            } catch {
                key = "";
            }
        }
        if (!key || !key.match(/^[A-Z]{2,}-\d+$/)) {
            setError(`Please provide a valid ${provider} issue key, for example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`);
            return;
        }
        setSubmitting(true);
        issue.externalIssueKey = key;
        const saved = await issue.commit();
        setSubmitting(false);
        if (!saved) {
            setError("Failed to save the association. The change is kept locally, retry to save it.");
            return;
        }
        onClose();
    };

    return <Modal className={hordeClasses.modal} isOpen={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 500, top: "24px", position: "absolute" } }} onDismiss={onClose}>
        <Stack horizontal verticalAlign="center" styles={{ root: { padding: 8 } }}>
            <Stack.Item grow><Text variant="mediumPlus">{provider}: Associate Issue</Text></Stack.Item>
            <IconButton iconProps={{ iconName: 'Cancel' }} ariaLabel="Close popup modal" onClick={onClose} />
        </Stack>
        {!!error &&
            <MessageBar messageBarType={MessageBarType.error} onDismiss={() => setError(undefined)} isMultiline={false}>{error}</MessageBar>
        }
        <Stack tokens={{ childrenGap: 16 }} styles={{ root: { padding: "12px 16px" } }}>
            <TextField label={`${provider} Issue Key`} placeholder={`Example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`} autoComplete="off"
                value={issueKey} onChange={(_, v) => setIssueKey(v ?? "")} />
            <Stack horizontal tokens={{ childrenGap: 12 }} horizontalAlign="end">
                <PrimaryButton text="Associate" disabled={submitting} onClick={associate} />
                <DefaultButton text="Cancel" disabled={submitting} onClick={onClose} />
            </Stack>
        </Stack>
    </Modal>;
};

// what we know about a phase's reproduction: its identity plus everywhere it's currently failing
export type PhaseInfo = {
    ref: TestPhaseRef;
    streams: Set<string>;
    sessionId?: string;
    outcome: TestPhaseOutcome;
    metas: Set<MetadataRef>;
};

// compact TestIssueDetails without a TestIssueContext, for pages with no single stream/test to scope one to
export const TestIssueDetailsCompact: React.FC<{ issue: TestIssueProxy, testNames: Map<string, string>, phases: Map<string, PhaseInfo>, streamsResolved: boolean }> = observer(({ issue, testNames, phases, streamsResolved }) => {
    const navigate = useNavigate();

    const [saveError, setSaveError] = useState<string | undefined>();
    const [externalAssociationShown, setExternalAssociationShown] = useState(false);
    const [confirmRemoveExternalShown, setConfirmRemoveExternalShown] = useState(false);

    const theme = getHordeTheme();
    const customClasses = getCustomClasses();

    const testIds = useMemo(() => Array.from(new Set(issue.phases?.map(p => p.testId) ?? [])), [issue]);

    // no TestIssueContext to derive this from, so mirror getPhaseCount: phases still reproducing right now
    const phaseCount = useMemo(() => Array.from(phases.values()).filter(info => info.streams.size > 0).length, [phases]);

    // colors phase/project tags the same way PhaseResultDetails does, scoped to just what we're showing here
    const streamColors = useMemo(() => {
        const colors = new DomainNameColors();
        const streamIds = Array.from(new Set(Array.from(phases.values()).flatMap(info => Array.from(info.streams))));
        const projectNames = streamIds.map(id => projectStore.projectByStreamId(id)?.name).filter((n): n is string => !!n);
        colors.setDomain(projectNames.concat(streamIds.map(id => getStreamName(id))));
        return colors;
    }, [phases]);

    // no stream context of our own, so fall back to a project seed stream
    useEffect(() => {
        if (!issue.externalIssueKey || !dashboard.externalIssueService) {
            return;
        }
        const streamId = phases.values().next().value?.streams.values().next().value ?? getProjectSeedStreams().at(0);
        if (!streamId) {
            return;
        }
        testIssueHandler.queryExternalIssues(streamId, [issue.externalIssueKey])
            .catch(reason => console.error(`Failed to query external issue state: ${reason}`));
    }, [issue, issue.externalIssueKey, phases]);

    // mirrors TestIssueDetails' commit helper, minus statusContext pause/resume
    const commitIssue = useCallback((apply: () => void, whatFailed: string) => {
        apply();
        setSaveError(undefined);
        return issue.commit()
            .then(saved => { if (!saved) setSaveError(`Failed to ${whatFailed}. The change is kept locally, retry to save it.`); })
            .catch(reason => setSaveError(`Failed to ${whatFailed}: ${reason}. The change is kept locally, retry to save it.`));
    }, [issue]);

    const externalList: IContextualMenuItem[] = [];
    if (dashboard.externalIssueService) {
        if (issue.externalIssueKey) {
            externalList.push({
                key: 'external_issue_view',
                text: `View Issue`,
                iconProps: { iconName: "Share" },
                href: `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}`,
                target: "_blank",
                style: { color: "unset", height: 25 }
            });
            externalList.push({
                key: 'external_issue_remove',
                iconProps: { iconName: "Delete" },
                text: `Remove`,
                style: { height: 25 },
                onClick: () => setConfirmRemoveExternalShown(true)
            });
        }
        externalList.push({
            key: 'external_issue_associate',
            iconProps: { iconName: "Link" },
            text: `Associate Issue`,
            style: { height: 25 },
            onClick: () => setExternalAssociationShown(true)
        });
    }

    const externalItems: ICommandBarItemProps[] = !externalList.length ? [] : [
        {
            key: 'external_items',
            text: dashboard.externalIssueService?.name ?? "???",
            style: { height: 19, fontSize: 11 },
            iconProps: { iconName: "Tag" },
            subMenuProps: { items: externalList }
        }
    ];

    return <Stack style={{ padding: 12 }}>
        {externalAssociationShown &&
            <AssociateExternalIssueModalCompact issue={issue} onClose={() => setExternalAssociationShown(false)} />
        }
        {confirmRemoveExternalShown &&
            <ConfirmChangeIssueModal
                title={`Remove ${dashboard.externalIssueService?.name ?? "???"}`}
                text='Are you sure you want to remove this association?'
                textButton="Remove"
                onClick={() => commitIssue(() => { issue.externalIssueKey = undefined }, "remove the association")}
                onClose={() => setConfirmRemoveExternalShown(false)}
            />
        }
        <Stack tokens={{ childrenGap: 8 }}>
            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 10 }} style={{ paddingBottom: 3, borderBottom: `1px solid ${theme.palette.neutralLight}` }}>
                <Stack style={{ minWidth: 60 }}>
                    <TestIssueStatus issue={issue} phaseCount={streamsResolved ? phaseCount : undefined} />
                </Stack>
                <TestIssueDisplayNameSimple issue={issue} />
                {!!externalItems.length &&
                    <CommandBar className={customClasses.actionBarAlt} styles={{ root: { height: 19, padding: 0, backgroundColor: "unset" } }} items={externalItems} onReduceData={() => undefined} />
                }
                <Stack grow />
            </Stack>
            {!!saveError &&
                <MessageBar messageBarType={MessageBarType.error} isMultiline={false} onDismiss={() => setSaveError(undefined)}>
                    {saveError}
                </MessageBar>
            }
            <EditableTextField key={`s-${issue.key}-${issue.updated}`} label="Summary" text={issue.summary}
                onChange={(value) => commitIssue(() => { issue.summary = value }, "save the summary")}
                placeholder="add a summary" disableMarkdown={true} />
            <EditableTextField key={`n-${issue.key}-${issue.updated}`} label="Notes" text={issue.notes}
                onChange={(value) => commitIssue(() => { issue.notes = value }, "save the notes")}
                placeholder="add notes" multiline={true} />
            {!!testIds.length &&
                <Stack tokens={{ childrenGap: 4 }} style={{ paddingTop: 4 }}>
                    <Text style={{ fontSize: 11, fontWeight: 600 }}>Failing Tests:</Text>
                    {!streamsResolved
                        ? <Spinner size={SpinnerSize.small} />
                        : !Array.from(phases.values()).some(info => info.streams.size)
                            ? <Text style={{ fontSize: 11 }}>Not reproduced anymore</Text>
                            : <Stack tokens={{ childrenGap: 6 }}>
                                {testIds.map(testId => {
                                    const phaseIds = (issue.phases ?? []).filter(p => p.testId === testId).map(p => p.phaseId);
                                    return <Stack key={testId} tokens={{ childrenGap: 3 }} style={{ ...issueStyles.phaseTag, marginBottom: 4 }}>
                                        <Text style={{ fontSize: 11, fontWeight: 600 }}>{testNames.get(testId) ?? testId}</Text>
                                        <Stack tokens={{ childrenGap: 4 }} style={{ paddingLeft: 12 }}>
                                            {phaseIds.map(phaseId => {
                                                const info = phases.get(phaseId);
                                                const phaseName = info?.ref.name ?? phaseId;
                                                const outcome = info?.outcome ?? TestPhaseOutcome.Unknown;
                                                const outcomeIcon = <Stack style={{ borderRadius: 3, background: getPhaseOutcomeColor(outcome), userSelect: 'none', flexShrink: 0 }} title={outcome}>
                                                    <FontIcon style={{ fontSize: 14, color: getPhaseOutcomeColor(outcome) }} iconName="SquareShapeSolid" />
                                                </Stack>;
                                                // truncates from the left, keeping the tail of the name visible, like PhaseResultDetails
                                                const nameStyle: React.CSSProperties = {
                                                    fontSize: 11, minWidth: 0, maxWidth: '93%',
                                                    whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis',
                                                    direction: 'rtl', textAlign: 'right'
                                                };
                                                // no reproducing stream for this phase, skip it
                                                if (!info?.streams.size) {
                                                    return null;
                                                }
                                                const streamsByProject = Array.from(info.streams).reduce((map, streamId) => {
                                                    const projectName = projectStore.projectByStreamId(streamId)?.name ?? "";
                                                    const list = map.get(projectName) ?? [];
                                                    list.push(streamId);
                                                    map.set(projectName, list);
                                                    return map;
                                                }, new Map<string, string[]>());
                                                const metaValues = Array.from(new Set(Array.from(info.metas).map(m => m.getValue('Platform') || m.getValues().at(0))));
                                                const phaseHref = info.sessionId && info.ref.key ? getPhaseViewUrl(info.sessionId, info.ref.key) : undefined;
                                                return <Stack key={phaseId} horizontal wrap verticalAlign="center" tokens={{ childrenGap: 5 }}>
                                                    {outcomeIcon}
                                                    {phaseHref
                                                        ? <Link style={nameStyle} href={phaseHref} onClick={(ev) => handleLinkClick(ev, () => navigate(phaseHref))} title="Open phase details">
                                                            {phaseName}
                                                        </Link>
                                                        : <Text style={nameStyle} title={phaseName}>{phaseName}</Text>
                                                    }
                                                    {Array.from(streamsByProject).map(([projectName, projectStreams]) =>
                                                        <Stack key={projectName} horizontal className={mergeStyles(issueStyles.linkTagSmall)}
                                                            style={{ padding: '2px 1px', borderColor: streamColors.get(projectName) }}>
                                                            <span style={{ fontSize: 11, whiteSpace: 'nowrap' }}>
                                                                <span>{projectName}&nbsp;</span>
                                                                {projectStreams.map(streamId =>
                                                                    <span key={streamId} style={{ ...issueStyles.linkTagSmall, padding: '1px 2px', marginLeft: 2, borderColor: streamColors.get(getStreamName(streamId)) }}>
                                                                        {getStreamName(streamId)}
                                                                    </span>
                                                                )}
                                                            </span>
                                                        </Stack>
                                                    )}
                                                    {!!metaValues.length &&
                                                        <Text style={{ fontSize: 11, userSelect: 'none', textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 200 }}
                                                            title={metaValues.join(', ')}>{metaValues.join(', ')}</Text>
                                                    }
                                                </Stack>;
                                            })}
                                        </Stack>
                                    </Stack>;
                                })}
                            </Stack>
                    }
                </Stack>
            }
        </Stack>
    </Stack>
});
