// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import {
    CheckboxVisibility, CommandBarButton, DetailsList, DetailsListLayoutMode, FontIcon, IColumn, IconButton, IObjectWithKey, Link,
    mergeStyles, Modal, ScrollablePane, Selection,
    SelectionMode, Stack, Text
} from "@fluentui/react";
import { observer } from "mobx-react-lite";
import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { getHordeTheme } from "horde/styles/theme";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { projectStore } from "horde/backend/ProjectStore";
import { ChangeButton } from "horde/components/ChangeButton";
import { TestPhaseOutcome } from "./api";
import { useDetailsSplit } from "./detailsSplit";
import { getJobParams, JobContext } from "./phaseCompare";
import { BaseMatchSummary, BaseState, baseMatchSummary, groupPreflightFailures, nearestBaseRun, PreflightFailureGroup } from "./preflightFailures";
import { getPhaseOutcomeColor, getStatusColors, isFailureOutcome, StatusBarStack, StatusPie, styles } from "./testAutomationCommon";
import { PhaseEventsPane } from "./testAutomationEvents";
import { getCustomClasses, issueStyles } from "./testAutomationIssueContext";
import { onRenderDetailsHeader, onRenderRowFactory, testIssueColor, TestIssueDisplayNameSimple } from "./testAutomationIssueList";
import { ChipTag } from "./testAutomationSummary";
import { getPhaseViewUrl, handleLinkClick } from "./testAutomationLinks";
import { comparisonContext } from "./testAutomationPhaseCompare";
import {
    COMPARE_PARAM, getTrackerUrl, initialFailureKey, ISSUES_PARAM, ISSUE_PARAM, PREFLIGHT_FAILURE_PARAM, searchParamString
} from "./testAutomationTracker";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { TestDataHandler, TestNameRef, TestPhaseStatus, TestSessionDetails } from "./testData";
import { EventLevel } from "./testEventsModel";
import { TestIssue, TestIssueType, testIssueHandler } from "./testIssue";

export type PreflightBase = { state: 'loading' } | { state: 'none' | 'failed', commitId: string }
    | { state: 'ready', commitId: string, baseCommitId: string, exact: boolean };
export type PreflightRow = IObjectWithKey & { group: PreflightFailureGroup<TestIssueType>, issue: TestIssueType, phaseName?: string };

// phaseRef is only set once a phase is expanded, so fall back to the test's own phase refs
export const toPreflightPhaseInputs = (phases: readonly TestPhaseStatus[], test?: Pick<TestNameRef, 'phases'>) => phases.map(p => ({
    key: p.key, name: p.name, outcome: p.outcome, failed: isFailureOutcome(p.outcome), errorFingerprint: p.errorFingerprint,
    phaseRefId: p.phaseRef?.id ?? test?.phases?.get(p.key)?.id
}));

export type PreflightHeader = { streamName: string, jobContext: JobContext };

type PaneProps = {
    rows: PreflightRow[], base: PreflightBase, testDataId: string, testId?: string, header: PreflightHeader,
    selectedKey?: string, onSelectedKeyChange: (key: string) => void,
    onOpenTracker: (issueKey: string) => void, onOpenPhase: (phaseKey: string) => void, renderDetails: (phaseKey: string) => React.ReactNode
};

const baseLabel = (state: BaseState, base: PreflightBase, known: boolean): string | undefined => {
    if (base.state === 'loading' || base.state === 'failed') return undefined;
    switch (state) {
        case 'introduced': return known ? `Passing in CI run ${base.commitId}` : 'Introduced by this preflight';
        case 'preexisting': return `Same as CI run ${base.commitId}`;
        case 'changed': return `Differs from CI run ${base.commitId}`;
        case 'unverified': return `Failing in CI run ${base.commitId}, no fingerprint to compare`;
        case 'missing': return `Did not run in CI run ${base.commitId}`;
        default: return 'No CI run';
    }
};

const shortBaseLabel = (state: BaseState, base: PreflightBase, known: boolean): string | undefined => {
    if (!baseLabel(state, base, known)) return undefined;
    switch (state) {
        case 'introduced': return known ? 'Passing in CI' : 'Introduced';
        case 'preexisting': return 'Same as CI';
        case 'changed': return 'Differs from CI';
        case 'unverified': return 'Failing in CI';
        case 'missing': return 'Not in CI';
        default: return 'No CI run';
    }
};

const PreflightStatusBadge: React.FC<{ row: PreflightRow, base: PreflightBase }> = observer(({ row, base }) => {
    const { issue, group } = row;
    issue.subscribeUpdated();
    testIssueHandler.subscribeToExternalIssuesUpdate();
    const full = baseLabel(group.baseState, base, !!group.issue);
    const text = shortBaseLabel(group.baseState, base, !!group.issue) ?? issue.status;
    // tint = does the failure match the base; none while the base is unknown
    const colors = getStatusColors();
    const tint = group.baseState === 'preexisting' ? colors.get(StatusColor.Success)
        : ['introduced', 'changed', 'missing'].includes(group.baseState) ? colors.get(StatusColor.Failure) : undefined;
    const noTint = base.state === 'loading' || base.state === 'failed';
    return <span data-status-badge style={{ display: 'inline-flex' }}>
        <ChipTag text={text} title={full ? `${full} \u00b7 ${issue.status}` : issue.status}
            cueColor={testIssueColor(!group.issue)} outcomeColor={noTint ? undefined : tint} />
    </span>;
});

const PassRatePie: React.FC<{ base: PreflightBase, passRate: BaseMatchSummary }> = ({ base, passRate }) => {
    const { matching, total } = passRate;
    const colors = getStatusColors();
    const compared = base.state === 'ready' && total > 0;
    const stack: StatusBarStack[] = compared ? [
        { value: matching / total * 100, title: 'matching the CI run', titleValue: `${matching}`, color: colors.get(StatusColor.Success)! },
        { value: (total - matching) / total * 100, title: 'not matching', titleValue: `${total - matching}`, color: colors.get(StatusColor.Failure)! }
    ] : [{ value: 100, title: 'No CI run', color: getHordeTheme().palette.neutralTertiary }];
    const title = compared ? `${matching} of ${total} failures match the CI run` : 'No CI run';
    // the pie's own title is ignored so the wrapper's reads as one text
    return <Stack data-pass-rate title={title} style={{ cursor: 'default', userSelect: 'none' }}>
        {StatusPie(stack, 9, { pointerEvents: 'none' })}
    </Stack>;
};

const PreflightHeaderRow: React.FC<{ header: PreflightHeader, base: PreflightBase, passRate: BaseMatchSummary }> = ({ header, base, passRate }) => {
    const { jobContext } = header;
    return <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }} style={{ paddingBottom: 4 }}>
        <Stack style={{ ...styles.streamBadge, width: 'auto' }} horizontalAlign="center" verticalAlign="center">
            <Text style={{ fontSize: 11, fontWeight: 600, whiteSpace: 'nowrap' }}>{header.streamName}</Text>
        </Stack>
        <ChangeButton job={jobContext.job} rangeCL={jobContext.rangeCL} />
        <PassRatePie base={base} passRate={passRate} />
        <Link href={`/job/${jobContext.job?.id}?step=${jobContext.step?.id}`} target="_blank">
            <Text style={{ fontSize: 12, whiteSpace: 'nowrap', color: getHordeTheme().semanticColors.link }}>View Job</Text>
        </Link>
        <Text style={{ fontSize: 12 }}>{baseHeader(base)}</Text>
    </Stack>;
};

const baseHeader = (base: PreflightBase): string => {
    switch (base.state) {
        case 'loading': return 'Loading base...';
        case 'failed': return `CI run at ${base.commitId} could not be loaded`;
        case 'none': return `No CI run of this test and configuration at or before ${base.commitId}`;
        default: return base.exact ? `Base: ${base.commitId}` : `Base: ${base.baseCommitId}, compared with CI run ${base.commitId}`;
    }
};

export const preflightRowKey = (group: PreflightFailureGroup<TestIssueType>) => group.key;

const rowKey = (row: PreflightRow) => preflightRowKey(row.group);

// same look as the fingerprint tag of the tracker details
const TagText: React.FC<{ children?: React.ReactNode, title?: string, fontSize?: number }> = ({ children, title, fontSize = 11 }) => {
    const theme = getHordeTheme();
    return <Stack className={mergeStyles(issueStyles.linkTagSmall)} title={title}>
        <Text style={{ fontSize, fontWeight: 600, color: theme.palette.neutralTertiary, cursor: 'default', whiteSpace: 'nowrap' }}>
            {children}
        </Text>
    </Stack>;
};

type GroupPhase = PreflightFailureGroup['phases'][number];

const noDecoration = { textDecoration: 'none' };
const bugLinkStyles = { root: { ...noDecoration, selectors: { ':hover': noDecoration, ':active': noDecoration } } };
// !important: Fluent's cell class adds 12px/8px padding and wins otherwise
const linkCellClass = mergeStyles({ paddingLeft: '4px !important', paddingRight: '0px !important' });

// like TestIssueSummarySimple without the 700px cap, so it truncates only at column overflow
const PreflightSummaryCell: React.FC<{ issue: TestIssueType }> = observer(({ issue }) => {
    issue.subscribeUpdated();
    return <Stack horizontal verticalAlign="center" verticalFill style={{ cursor: 'default', minWidth: 0 }}>
        <Text style={{ fontSize: 11, overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' }} title={issue.summary}>
            {issue.summary}
        </Text>
    </Stack>;
});

type BlockProps = { phase: GroupPhase, fingerprint?: string, expanded: boolean, onToggle: () => void, label?: string } &
    Pick<PaneProps, 'testDataId' | 'header' | 'onOpenPhase' | 'renderDetails'>;

const PhaseBlock: React.FC<BlockProps> = ({ phase, fingerprint, expanded, onToggle, label, testDataId, header, onOpenPhase, renderDetails }) => {
    const customClasses = getCustomClasses();
    const iconColor = getPhaseOutcomeColor(phase.outcome as TestPhaseOutcome);
    const outcomeTitle = fingerprint ? `${phase.outcome} [!${fingerprint.slice(0, 2)}]` : phase.outcome;

    return <Stack data-phase-block={phase.key}>
        <Stack data-phase-header={phase.key} style={{ ...issueStyles.phaseTag, cursor: 'pointer' }} horizontal horizontalAlign="start"
            verticalAlign="center" tokens={{ childrenGap: 5 }} onClick={onToggle}>
            <Stack style={{ paddingRight: 2 }}>
                <FontIcon style={{ fontSize: 12 }} iconName={expanded ? "ChevronDown" : "ChevronRight"} />
            </Stack>
            <Stack style={{ marginRight: 2, borderRadius: 3, background: iconColor }} title={outcomeTitle}>
                <FontIcon style={{ fontSize: 14, color: iconColor }} iconName="SquareShapeSolid" />
            </Stack>
            <Text title={phase.name} onClick={ev => ev.stopPropagation()} style={{
                maxWidth: 'calc(100vw - 500px)', cursor: 'text', fontSize: 12, fontWeight: 800, textOverflow: 'ellipsis',
                overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right'
            }}>{phase.name}</Text>
        </Stack>
        {expanded && <Stack style={{ paddingTop: 5, paddingLeft: 10, paddingRight: 10 }}>
            <Stack style={{ marginLeft: 8, marginTop: 10 }}>
                <Stack horizontal tokens={{ childrenGap: 8 }} verticalAlign="center" disableShrink>
                    <CommandBarButton
                        className={customClasses.actionBar}
                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                        iconProps={{ iconName: "BranchCompare" }}
                        href={`${getPhaseViewUrl(testDataId, phase.key)}&${COMPARE_PARAM}=1`}
                        onClick={ev => handleLinkClick(ev, () => onOpenPhase(phase.key))}
                        text="Compare"
                        title="Open the phase with the comparison view" />
                    {!!fingerprint && <TagText title="Fingerprint" fontSize={9}>{`!${fingerprint}`}</TagText>}
                    {!!label && <TagText title="CI">{label}</TagText>}
                </Stack>
                <Stack>{renderDetails(phase.key)}</Stack>
            </Stack>
        </Stack>}
    </Stack>;
};

const PreflightDetails: React.FC<PaneProps & { row: PreflightRow }> = ({ row, base, testDataId, header, onOpenPhase, renderDetails }) => {
    const { group } = row;
    const [open, setOpen] = useState<ReadonlySet<string>>(() => new Set([group.phases[0].key]));
    const toggle = (key: string) => setOpen(prev => {
        const next = new Set(prev);
        if (!next.delete(key)) next.add(key);
        return next;
    });

    return <Stack>
        {group.phases.map(p => <PhaseBlock key={p.key} phase={p} fingerprint={p.fingerprint} expanded={open.has(p.key)}
            onToggle={() => toggle(p.key)} label={baseLabel(p.baseState, base, !!group.issue)} testDataId={testDataId} header={header}
            onOpenPhase={onOpenPhase} renderDetails={renderDetails} />)}
    </Stack>;
};

export const PreflightFailuresPane: React.FC<PaneProps> = (props) => {
    const { rows, base, testDataId, testId, header, onOpenTracker, onSelectedKeyChange } = props;
    const { containerRef, detailsHeight, onResizerPointerDown } = useDetailsSplit(
        { storageKey: 'preflight', minDetailsHeight: 200, minListHeight: 200, defaultRatio: 0.6 });
    const [selectedKey, setSelectedKey] = useState(props.selectedKey);
    // the prop is the URL value, which can change from outside
    useEffect(() => setSelectedKey(props.selectedKey), [props.selectedKey]);
    const onChangeRef = useRef(onSelectedKeyChange);
    onChangeRef.current = onSelectedKeyChange;
    // default and URL-driven selection is transient: only user picks write the URL
    const programmaticRef = useRef(false);
    // DetailsList re-indexes the selection on a re-sort outside our guard; the same key is not a new pick
    const shownKeyRef = useRef<string>();
    const selection = useMemo(() => new Selection({
        getKey: item => rowKey(item as PreflightRow),
        onSelectionChanged: () => {
            const item = selection.getSelection()[0] as PreflightRow | undefined;
            if (!item) return;
            if (programmaticRef.current || rowKey(item) === shownKeyRef.current) return;
            // a stored default would stay on a stale row after a re-sort
            shownKeyRef.current = rowKey(item);
            setSelectedKey(rowKey(item));
            onChangeRef.current(rowKey(item));
        }
    }), []);

    // fall back to the first row only once the base has settled, or it is picked before the rows re-sort
    const passRate = useMemo(() => baseMatchSummary(rows.map(r => r.group)), [rows]);
    const selected = rows.find(r => rowKey(r) === selectedKey) ?? (base.state === 'loading' ? undefined : rows[0]);
    const selectedRowKey = selected && rowKey(selected);
    useEffect(() => {
        shownKeyRef.current = selectedRowKey;
        programmaticRef.current = true;
        try {
            selection.setItems(rows, false);
            if (selectedRowKey !== undefined && !selection.isKeySelected(selectedRowKey)) {
                // setKeySelected does not drop the previous row in single mode
                selection.setAllSelected(false);
                selection.setKeySelected(selectedRowKey, true, false);
            }
        } finally { programmaticRef.current = false; }
    }, [rows, selection, selectedRowKey]);

    const columns: IColumn[] = useMemo(() => [
        {
            key: 'links', name: '', minWidth: 10, maxWidth: 10, isResizable: false, className: linkCellClass, headerClassName: linkCellClass,
            onRender: (row: PreflightRow) => row.group.issue && !!testId &&
                <Stack horizontalAlign="center">
                    <Link href={getTrackerUrl({ testId, sessionId: testDataId, issueKey: row.group.issue.key })} title="Open in tracker"
                        onClick={ev => handleLinkClick(ev, () => onOpenTracker(row.group.issue!.key))}
                        style={{ display: 'flex', alignItems: 'center' }} styles={bugLinkStyles}>
                        <FontIcon iconName="Bug" style={{ fontSize: 14 }} />
                    </Link>
                </Stack>
        },
        {
            key: 'status', name: 'Status', minWidth: 90, maxWidth: 130, isResizable: false,
            onRender: (row: PreflightRow) => <Stack style={{ paddingTop: 1 }}><PreflightStatusBadge row={row} base={base} /></Stack>
        },
        {
            key: 'issueKey', name: 'Issues', minWidth: 80, maxWidth: 100, isResizable: false,
            onRender: (row: PreflightRow) => row.group.fingerprints.length
                ? <TestIssueDisplayNameSimple issue={row.issue} />
                : <Stack style={{ padding: 4 }}><Text style={{ fontSize: 11, fontWeight: 800, whiteSpace: 'nowrap' }}>{row.phaseName}</Text></Stack>
        },
        {
            key: 'details', name: 'Details', minWidth: 415, isResizable: true,
            onRender: (row: PreflightRow) => <Stack style={{ paddingTop: 1 }}><PreflightSummaryCell issue={row.issue} /></Stack>
        },
        {
            key: 'phases', name: 'Phases', minWidth: 60, maxWidth: 90, isResizable: false,
            onRender: (row: PreflightRow) => <Text style={{ fontSize: 11 }}>{row.group.phases.length}</Text>
        }
    ], [base, testId, testDataId, onOpenTracker]);

    const theme = getHordeTheme();
    const onRenderRow = useMemo(() => onRenderRowFactory<PreflightRow>(
        item => selection.isKeySelected(rowKey(item)),
        item => {
            if (!item) return;
            // re-clicking the default row picks it, so a later re-sort keeps it
            setSelectedKey(rowKey(item));
            onChangeRef.current(rowKey(item));
            selection.setKeySelected(rowKey(item), true, false);
        }), [selection]);

    return <div ref={containerRef} style={{ display: 'flex', flexDirection: 'column', height: '100%', minHeight: 0 }}>
        <PreflightHeaderRow header={header} base={base} passRate={passRate} />
        {!rows.length && <Text style={{ fontSize: 13 }}>No failed or interrupted phase in this session.</Text>}
        {!!rows.length && <>
            <div style={{ flex: '1 1 auto', minHeight: 0, position: 'relative' }}>
                <ScrollablePane>
                    <DetailsList styles={{ root: { overflowX: 'hidden !important' } }} compact items={rows} columns={columns}
                        layoutMode={DetailsListLayoutMode.justified} selection={selection}
                        selectionMode={SelectionMode.single} checkboxVisibility={CheckboxVisibility.hidden} getKey={rowKey} setKey={testDataId}
                        onShouldVirtualize={() => false} onRenderRow={onRenderRow} onRenderDetailsHeader={onRenderDetailsHeader} />
                </ScrollablePane>
            </div>
            <div data-resizer onPointerDown={onResizerPointerDown}
                style={{
                    height: 6, marginTop: 4, marginBottom: 4, flexShrink: 0, cursor: 'row-resize',
                    backgroundColor: theme.palette.neutralLighter, borderRadius: 3, touchAction: 'none'
                }} />
            <Stack style={{ height: detailsHeight, flexShrink: 0, minHeight: 0, overflow: 'auto' }}>
                {selected && <PreflightDetails key={rowKey(selected)} {...props} row={selected} />}
            </Stack>
        </>}
    </div>;
};

const toPaneBase = (
    loading: boolean, base: TestSessionDetails | undefined, baseEntry: { commitId: string, exact: boolean } | undefined, sessionCommitId: string
): PreflightBase => {
    if (loading) return { state: 'loading' };
    if (base) return { state: 'ready', commitId: base.commitId, baseCommitId: sessionCommitId, exact: baseEntry?.exact ?? true };
    if (baseEntry) return { state: 'failed', commitId: baseEntry.commitId };
    return { state: 'none', commitId: sessionCommitId };
};

const firstErrorLine = (events: { level: string, message: string }[] | undefined) =>
    events?.find(e => e.level === EventLevel.Critical || e.level === EventLevel.Error)?.message.split('\n')[0].slice(0, 300);

// Loads the test's phase refs; the tick changes on arrival so callers re-run their grouping
export const useTestPhases = (handler: TestDataHandler, sessionDetails: TestSessionDetails | undefined): number => {
    const [tick, setTick] = useState(0);
    const test = sessionDetails?.test;
    const testStatus = test ? handler.getStatusStream(sessionDetails.streamId)?.tests.get(test) : undefined;

    useEffect(() => {
        if (!testStatus || testStatus.test.phases) return;
        let active = true;
        handler.queryTestPhases(testStatus).then(() => { if (active) setTick(t => t + 1); });
        return () => { active = false; };
    }, [testStatus, handler]);

    return tick;
};

export const PreflightFailuresModal: React.FC<{
    sessionDetails: TestSessionDetails, handler: TestDataHandler, onDismiss: () => void
}> = observer(({ sessionDetails, handler, onDismiss }) => {
    const [baseDetails, setBaseDetails] = useState<{ loading: boolean, base?: TestSessionDetails }>({ loading: true });
    const phasesLoadedTick = useTestPhases(handler, sessionDetails);

    testIssueHandler.subscribeToIndexUpdate();
    // the session history behind the base lookup fills asynchronously
    handler.subscribeToQueryLoading();
    handler.subscribeToSubQueryLoading();

    const { test, meta } = sessionDetails;
    const history = test && meta ? handler.getStatusStream(sessionDetails.streamId)?.tests.get(test)?.sessions.get(meta)?.history : undefined;
    const nearest = history ? nearestBaseRun(history, sessionDetails.commitOrder) : undefined;
    const baseEntry = nearest?.run;
    const baseExact = nearest?.exact ?? true;
    const baseTestDataId = baseEntry?.testDataId;

    useEffect(() => {
        let active = true;
        if (!baseTestDataId) {
            setBaseDetails({ loading: false });
            return;
        }
        setBaseDetails({ loading: true });
        handler.queryTestData(baseTestDataId).then(base => { if (active) setBaseDetails({ loading: false, base }); });
        return () => { active = false; };
    }, [baseTestDataId, handler]);

    const base = baseDetails.base;
    const issueIndex = testIssueHandler.indexUpdated;
    const groups = useMemo(() => {
        void issueIndex;
        void phasesLoadedTick;
        const issues = test ? testIssueHandler.getAllIssuesByTestId(test.id) : [];
        const basePhases = base?.phases.map(p => ({
            key: p.key, ran: p.outcome !== TestPhaseOutcome.NotRun && p.outcome !== TestPhaseOutcome.Skipped,
            failed: isFailureOutcome(p.outcome), errorFingerprint: p.errorFingerprint
        }));
        return groupPreflightFailures<TestIssueType>(toPreflightPhaseInputs(sessionDetails.phases, test), issues, basePhases);
    }, [sessionDetails, test, base, issueIndex, phasesLoadedTick]);

    // one stable proxy per new group so its lazily loaded summary survives re-renders
    const proxyStore = useRef<{ id: string, map: Map<string, TestIssue> }>();
    if (proxyStore.current?.id !== sessionDetails.testDataId) proxyStore.current = { id: sessionDetails.testDataId, map: new Map() };
    const proxies = proxyStore.current.map;
    const rows: PreflightRow[] = useMemo(() => groups.map(group => {
        const key = preflightRowKey(group);
        let proxy = proxies.get(key);
        if (!proxy) {
            proxy = new TestIssue(group.fingerprints.slice(0, 1));
            proxies.set(key, proxy);
        }
        return { group, issue: group.issue ?? proxy, phaseName: group.phases[0].name };
    }), [groups, proxies]);

    const newKeys = rows.filter(r => !r.group.issue).map(rowKey).join(',');
    const rowsRef = useRef(rows);
    rowsRef.current = rows;
    useEffect(() => {
        let active = true;
        const pending = rowsRef.current.filter(r => !r.group.issue && !r.issue.summary);
        // one request at a time, in list order, so a long list does not flood the backend
        (async () => {
            for (const r of pending) {
                if (!active) return;
                const phase = sessionDetails.phases.find(p => p.key === r.group.phases[0].key);
                try {
                    const line = phase ? firstErrorLine(await phase.fetchEventStream()) : undefined;
                    if (active && line) {
                        r.issue.summary = line;
                        (r.issue as TestIssue).setUpdated();
                    }
                } catch { }
            }
        })();
        return () => { active = false; };
    }, [newKeys, sessionDetails]);

    const knownKeys = Array.from(new Set(rows.map(r => r.group.issue?.externalIssueKey).filter((k): k is string => !!k))).join(',');
    useEffect(() => {
        if (!knownKeys || !dashboard.externalIssueService) return;
        testIssueHandler.queryExternalIssues(sessionDetails.streamId, knownKeys.split(','))
            .catch(reason => console.error(`Failed to query external issue states: ${reason}`));
    }, [knownKeys, sessionDetails.streamId]);

    // no history yet while its queries run means the base is still coming
    const historyPending = !history && (handler.queryLoading || handler.subQueryLoading);
    const baseLoading = baseDetails.loading;
    const baseCommitId = baseEntry?.commitId;
    const sessionCommitId = sessionDetails.commitId;
    const paneBase = useMemo(
        () => toPaneBase(
            baseLoading || historyPending, base,
            baseCommitId === undefined ? undefined : { commitId: baseCommitId, exact: baseExact }, sessionCommitId),
        [baseLoading, historyPending, base, baseCommitId, baseExact, sessionCommitId]);

    const testId = test?.id;
    const onOpenTracker = useCallback((issueKey: string) => {
        onDismiss();
        if (testId) {
            handler.setSearchParam(ISSUES_PARAM, testId);
            handler.setSearchParam(ISSUE_PARAM, issueKey);
        }
    }, [handler, onDismiss, testId]);
    const onOpenPhase = useCallback((phaseKey: string) => {
        onDismiss();
        // in memory: a URL flag would queue a history replace that can swallow the phase push
        comparisonContext.setEnable();
        handler.setSearchParam('phase', phaseKey);
    }, [handler, onDismiss]);

    // read once: the pane owns the selection after mount
    const [initialKey] = useState(() => {
        const urlKey = searchParamString(handler.getSearchParam(PREFLIGHT_FAILURE_PARAM));
        return initialFailureKey(urlKey, userStorage.getItem(StoreKey.PreflightNavInfo), sessionDetails.testDataId);
    });
    const onSelectedKeyChange = useCallback((key: string) => {
        handler.setSearchParam(PREFLIGHT_FAILURE_PARAM, key, true);
        userStorage.setItem(StoreKey.PreflightNavInfo, { testDataId: sessionDetails.testDataId, failureKey: key });
    }, [handler, sessionDetails.testDataId]);

    const header: PreflightHeader = {
        streamName: projectStore.streamById(sessionDetails.streamId)?.fullname ?? sessionDetails.streamId,
        jobContext: getJobParams(sessionDetails, handler)
    };

    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true}
        styles={{ main: { padding: 4, width: 'calc(100vw - 300px)', hasBeenOpened: false, top: "80px" } }} onDismiss={() => onDismiss()}>
        <Stack grow>
            <Stack horizontal verticalAlign="center">
                <Text style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>Preflight Issues - {sessionDetails.name}</Text>
                <Stack grow />
                <Stack className="Close">
                    <IconButton iconProps={{ iconName: 'Cancel' }} ariaLabel="Close popup modal" onClick={onDismiss} />
                </Stack>
            </Stack>
            <Stack style={{ padding: '4px 8px', overflow: "auto", height: 'calc(100vh - 150px)' }}>
                <PreflightFailuresPane rows={rows} base={paneBase} testDataId={sessionDetails.testDataId} testId={test?.id} header={header}
                    renderDetails={key => {
                        const phase = sessionDetails.phases.find(p => p.key === key);
                        return phase ? <PhaseEventsPane phase={phase} /> : null;
                    }}
                    selectedKey={initialKey} onSelectedKeyChange={onSelectedKeyChange}
                    onOpenTracker={onOpenTracker} onOpenPhase={onOpenPhase} />
            </Stack>
        </Stack>
    </Modal>;
});
