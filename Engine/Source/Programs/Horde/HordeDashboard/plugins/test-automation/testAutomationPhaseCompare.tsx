// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { getHordeTheme } from "horde/styles/theme";
import { getJobParams, PhaseComparisonContext } from "./phaseCompare";
import { nearestBaseRun } from "./preflightFailures";
import { MetadataRef, PhaseSessionResult, TestDataHandler, TestNameRef, TestPhaseStatus, TestSessionStatus } from "./testData";
import { observer } from "mobx-react-lite";
import React, { useCallback, useEffect, useMemo, useState } from "react";
import { FontIcon, IComboBoxOption, Link, Spinner, SpinnerSize, Stack, Text } from "@fluentui/react";
import { DomainNameColors, getPhaseSessionStatusColor, PhaseHistoryGraphWidget, StreamSelector } from "./testAutomationCommon";
import { buildMetaTabs, CHIP_UNIT, fingerprintTag, matchKnownIssue } from "./metaTabs";
import { MetaTabStrip, MetaValueChip } from "./metaTabStrip";
import { distinguishingKeys, groupKeysByFork, metaValueDomain, narrowMetas, pruneNarrowFilter, toggleNarrowValue, widenFrom, NarrowEntry, NarrowFilter } from "./metaNarrowing";
import dashboard from "horde/backend/Dashboard";
import { ChangeButton } from "horde/components/ChangeButton";
import { PhaseEventsPane } from "./testAutomationEvents";
import { KnownTestIssueHoverCard, testIssueColor } from "./testAutomationIssueList";
import { testIssueHandler, TestIssueType } from "./testIssue";
import { ENV_PARAM, ENV_STREAM_PARAM, getTrackerUrl, ISSUES_PARAM, ISSUE_PARAM, metaKeyOf, metaLabelOf } from "./testAutomationTracker";

export const comparisonContext = new PhaseComparisonContext();

// the context commit's own run, else the closest earlier one
const selectCommitRun = (history: readonly PhaseSessionResult[]): boolean => {
    const exact = history.find(s => s.commitId === comparisonContext.commitId);
    const run = exact ?? (comparisonContext.commitOrder !== undefined ? nearestBaseRun(history, comparisonContext.commitOrder)?.run : undefined);
    if (!run) return false;
    comparisonContext.setTestSesssionId(run.sessionId);
    comparisonContext.setPhaseStatus(undefined);
    return true;
};

const onClickItem = (session: PhaseSessionResult) => {
    comparisonContext.setTestSesssionId(session.sessionId);
    comparisonContext.setPhaseStatus(undefined);
}

export const PhaseComparisonPane: React.FC<{ test: TestNameRef, meta?: MetadataRef, phaseKey: string, streamId?: string, focusedSessionId?: string, handler: TestDataHandler, onDismiss: () => void }> = observer(({test, meta, phaseKey, streamId, focusedSessionId, handler, onDismiss}) => {
    const hordeTheme = getHordeTheme();
    const isFromGridView = !!handler.getSearchParam('grid');

    comparisonContext.subscribe();
    handler.subscribeToPhaseQueryLoading();
    handler.subscribeToSubPhaseQueryLoading();
    handler.subscribeToSubQueryLoading();
    handler.subscribeToQueryLoading();

    comparisonContext.setStreamId(comparisonContext.streamId ?? streamId);
    const streamStatus = useMemo(
        () => !!comparisonContext.streamId? handler.getStatusStream(comparisonContext.streamId) : undefined
        , [comparisonContext.streamId, handler.subQueryLoading, handler.queryLoading]);
    const phaseSessionMetaStatus = useMemo(
        () => new Map(streamStatus?.tests.get(test)?.sessions.entries().filter(([_, status]) => status.phaseHistories.get(phaseKey)?.length ?? 0 > 0))
        , [test, phaseKey, handler.phaseQueryLoading, handler.subPhaseQueryLoading, streamStatus]);
    const commonMetaKeys =  useMemo(
        () => phaseSessionMetaStatus.size === 1 ? undefined : MetadataRef.identifyCommonKeys(phaseSessionMetaStatus.keys().toArray())
        , [phaseSessionMetaStatus]);
    const metas = useMemo(
        () => new Map(
            phaseSessionMetaStatus.entries().map<[string, {ref: MetadataRef, session: PhaseSessionResult}]>(
                ([meta, status]) => [metaKeyOf(meta.getValues()), {ref: meta, session: status.phaseHistories.get(phaseKey)![0]}]
            )
        )
        , [phaseSessionMetaStatus, phaseKey]);
    const options: IComboBoxOption[] = useMemo(
        () => metas.keys().toArray().sort(
            (a, b) => !meta? a.localeCompare(b): (metas.get(b)!.ref.affinityScale(meta) - metas.get(a)!.ref.affinityScale(meta)) || a.localeCompare(b)
        ).map(key => ({key: key, text: commonMetaKeys? metaLabelOf(metas.get(key)!.ref.getValuesExcept(commonMetaKeys)) : metaLabelOf(metas.get(key)!.ref.getValues().slice(1)), data: metas.get(key)}))
        , [metas, meta, commonMetaKeys]);

    const keys = useMemo(() => distinguishingKeys(options.map(o => (o.data.ref as MetadataRef).orderedKeys), commonMetaKeys ?? []), [options, commonMetaKeys]);
    const entries: NarrowEntry[] = useMemo(() => options.map(o => ({
        key: o.key as string,
        values: Object.fromEntries(keys.map(k => [k, (o.data.ref as MetadataRef).getValue(k)]))
    })), [options, keys]);
    const [narrowFilter, setNarrowFilter] = useState<NarrowFilter>(new Map());
    const [hoveredKey, setHoveredKey] = useState<string | undefined>();
    useEffect(() => {
        setNarrowFilter(f => pruneNarrowFilter(f, entries));
    }, [entries]);
    // one metadata has nothing to fork on, the path below still lists its values
    const narrowing = useMemo(() => narrowMetas(entries, options.length > 1 ? keys : [], narrowFilter), [entries, keys, narrowFilter, options.length]);

    const metaKey = comparisonContext.metaKey;
    // plain read keeps the observer subscribed and keys the memo
    const indexUpdate = testIssueHandler.indexUpdated;
    const knownIssues = useMemo(() => {
        void indexUpdate; // issue index changed, recompute
        const known = new Map<string, TestIssueType>();
        options.forEach(o => {
            const session = o.data.session as PhaseSessionResult;
            const issues = session.phaseRef ? testIssueHandler.getAllIssuesByPhaseId(session.phaseRef) : testIssueHandler.getAllIssuesByTestId(test.id);
            const issue = matchKnownIssue(issues, session.errorFingerprint);
            if (issue) known.set(o.key as string, issue);
        });
        return known;
    }, [options, test.id, indexUpdate]);

    const tabs = useMemo(() => buildMetaTabs(options.map(o => ({
        key: o.key as string,
        label: o.text as string,
        outcomeColor: getPhaseSessionStatusColor(o.data.session),
        current: o.data.ref === meta,
        fingerprint: (o.data.session as PhaseSessionResult).errorFingerprint
    })), metaKey), [options, meta, metaKey]);

    const forkColors = useMemo(() => {
        const colors = new DomainNameColors();
        colors.setDomain(metaValueDomain(entries, keys));
        return colors;
    }, [entries, keys]);

    const onClickSwap = useCallback(() => {
        const compareTestDataId = comparisonContext.phaseStatus?.testDataId;
        if (!!compareTestDataId && !!streamId && !!meta && !!focusedSessionId) {
            comparisonContext.setMetaKey(metaKeyOf(meta.getValues()));
            const testSessionId = handler.getStatusStream(streamId)?.tests.get(test)?.getPhaseSessions(phaseKey, meta)?.find(p => p.id === focusedSessionId)?.sessionId;
            comparisonContext.setTestSesssionId(testSessionId);
            comparisonContext.setPhaseStatus(undefined);
            comparisonContext.setStreamId(streamId);
            handler.setSearchParam('session', compareTestDataId);
        }
    }, [phaseKey, test, streamId, meta, focusedSessionId])

    const autoSelectSession = useCallback(() => {
        const selectedMeta = options.find(o => o.key === comparisonContext.metaKey)!.data!.ref as MetadataRef;
        const selectedMetaHistory = handler.getStatusStream(comparisonContext.streamId!)?.tests.get(test)?.sessions.get(selectedMeta)?.getPhaseSessions(phaseKey);
        if (!!selectedMetaHistory && selectedMetaHistory.length > 0) {
            // select matching commit Id
            if (!!comparisonContext.commitId && selectCommitRun(selectedMetaHistory)) return;
            // select latest
            comparisonContext.setTestSesssionId(selectedMetaHistory[0].sessionId)
            return;
        }
        comparisonContext.setTestSesssionId(undefined);
    }, [test, phaseKey, options]);

    const selectMeta = useCallback((key: string) => {
        comparisonContext.setMetaKey(key);
        comparisonContext.setPhaseStatus(undefined);
        comparisonContext.jobParams = undefined;
        autoSelectSession();
    }, [autoSelectSession]);

    useEffect(() => {
        if (comparisonContext.isLoadingPhase) return;
        // handle loading target stream
        if (!options.length && comparisonContext.streamId) {
            comparisonContext.setLoadingPhase(true);
            handler.queryTestSessions(test, comparisonContext.streamId, true)
                .then(() => {
                    // Try to find a matching test session result to load
                    const testMetaStatus = handler.getStatusStream(comparisonContext.streamId!)?.tests.get(test);
                    let sessionStatus: TestSessionStatus | undefined = !!meta && testMetaStatus?.sessions.has(meta)? testMetaStatus?.sessions.get(meta) : undefined;
                    if (!sessionStatus) {
                        const searchedMetaKey = comparisonContext.metaKey ?? (meta ? metaKeyOf(meta.getValues()) : undefined);
                        sessionStatus = testMetaStatus?.sessions.entries().find(
                            ([m, ]) => !searchedMetaKey || metaKeyOf(m.getValues()) === searchedMetaKey
                        )?.[1];
                        if (!sessionStatus && !!searchedMetaKey && !!testMetaStatus && testMetaStatus.sessions.size > 0) {
                            // if we still can't find a matching meta then take the first one
                            sessionStatus = testMetaStatus.sessions.values().find(() => true);
                        }
                    }
                    const testSession = sessionStatus?.getLastSession();
                    if (!testSession || !testSession.testDataId) {
                        // no session available, then nothing to load
                        comparisonContext.setLoadingPhase(false);
                        comparisonContext.setUpdated();
                        return;
                    }
                    handler.queryTestData(testSession.testDataId).then(
                        test => {
                            if (!!test) {
                                const phase = test.phases.find(p => p.key === phaseKey);
                                if (!!phase) {
                                    handler.queryPhaseSessions([phase], comparisonContext.streamId!, true)
                                        .then(() => {
                                            // force auto selection once the stream is loaded
                                            comparisonContext.setLoadingPhase(false);
                                            comparisonContext.setUpdated();
                                        });
                                    return;
                                }
                                // TODO: load another test session from another meta to try to find a matching phase key
                            }
                            // no session available, then nothing to load
                            comparisonContext.setLoadingPhase(false);
                            comparisonContext.setUpdated();
                        });
            });
        }
    }, [comparisonContext.streamId, options]);

    useEffect(() => {
        if (comparisonContext.isLoadingPhase || !!comparisonContext.phaseStatus) return;
        // handle loading target phase
        if (comparisonContext.testSessionId && comparisonContext.metaKey) {
            const meta = options.find(o => o.key === comparisonContext.metaKey)?.data.ref;
            const metaStatus = streamStatus?.tests.get(test)?.sessions.get(meta);
            const testSession = metaStatus?.history.find(s => s.id === comparisonContext.testSessionId);
            if (!!testSession?.testDataId) {
                comparisonContext.setLoadingPhase(true);
                handler.queryTestData(testSession.testDataId).then(
                    test => {
                        if (!!test) {
                            comparisonContext.jobParams = getJobParams(test, handler);
                            comparisonContext.commitId = test.commitId;
                            comparisonContext.commitOrder = test.commitOrder;
                            const phase = test.phases.find(p => p.key === phaseKey);
                            if (!!phase) {
                                handler.queryPhaseSessions([phase], comparisonContext.streamId!, true)
                                    .then(() => comparisonContext.setPhaseStatus(phase));
                                return;
                            }
                        }
                        // no session or phase available, then nothing to load
                        comparisonContext.setLoadingPhase(false);
                        comparisonContext.setUpdated();
                    });
            }
        }
    }, [comparisonContext.updated, options]);

    useEffect(() => {
        if (!options.length || comparisonContext.isLoadingPhase) {
            return;
        }
        // auto selection
        if (!!comparisonContext.metaKey) {
            if (!options.find(o => o.key === comparisonContext.metaKey)) {
                // invalid meta key
                const stream = comparisonContext.streamId;
                comparisonContext.reset();
                comparisonContext.setEnable();
                comparisonContext.setStreamId(stream);
            }
        }
        if (!!meta && !comparisonContext.metaKey) {
            const selectedMetaKey = metaKeyOf(meta.getValues());
            if (metas.has(selectedMetaKey)) {
                comparisonContext.setMetaKey(selectedMetaKey);
            }
        }
        if (!!comparisonContext.streamId && !!comparisonContext.metaKey) {
            const selectedMeta = options.find(o => o.key === comparisonContext.metaKey)!.data!.ref as MetadataRef;
            const selectedMetaHistory = streamStatus?.tests.get(test)?.sessions.get(selectedMeta)?.getPhaseSessions(phaseKey);
            if (!!selectedMetaHistory && selectedMetaHistory.length > 0) {
                if (!!comparisonContext.commitId && selectCommitRun(selectedMetaHistory)) return;
                if (!!focusedSessionId) {
                    const focusedIndex = selectedMetaHistory.findIndex(s => s.id === focusedSessionId);
                    if (focusedIndex !== -1) {
                        const errorFingerPrint = selectedMetaHistory[focusedIndex].errorFingerprint;
                        if (!!errorFingerPrint) {
                            // get previous error
                            const previousErrorIndex = focusedIndex + selectedMetaHistory.slice(focusedIndex).findIndex(s => s.errorFingerprint !== errorFingerPrint);
                            if (previousErrorIndex > focusedIndex) {
                                comparisonContext.setTestSesssionId(selectedMetaHistory[previousErrorIndex].sessionId)
                                comparisonContext.setPhaseStatus(undefined);
                                return;
                            }
                        }
                        // get previous available session
                        if (focusedIndex + 1 < selectedMetaHistory.length) {
                            comparisonContext.setTestSesssionId(selectedMetaHistory[focusedIndex + 1].sessionId)
                            comparisonContext.setPhaseStatus(undefined);
                            return;
                        }
                    }
                }
            }
            autoSelectSession();
            comparisonContext.setPhaseStatus(undefined);
        }
    }, [meta, test, phaseKey, focusedSessionId, options, streamStatus, comparisonContext.isLoadingPhase])

    const selectedMeta = !!comparisonContext.metaKey ? options.find(o => o.key === comparisonContext.metaKey)?.data?.ref as MetadataRef : undefined;

    // streams with this test, current one always listed
    const availableStreams = handler.getStreamsWithTest(test);
    if (!!comparisonContext.streamId && !availableStreams.includes(comparisonContext.streamId)) {
        availableStreams.push(comparisonContext.streamId);
    }

    const hoveredEntry = hoveredKey !== undefined ? entries.find(e => e.key === hoveredKey) : undefined;
    // the hovered metadata, else the selected one, is described right of the labels
    const shownEntry = hoveredEntry ?? entries.find(e => e.key === metaKey);
    const shownValues = keys.flatMap(k => { const v = shownEntry?.values[k]; return v !== undefined ? [[k, v] as const] : []; });

    const forkCount = (value: string) => narrowing.forkingKey === undefined ? 0 : entries.filter(e => e.values[narrowing.forkingKey!] === value).length;
    const tabByKey = new Map(tabs.map(t => [t.key, t]));
    const orderedTabs = groupKeysByFork(entries, narrowing.forkingKey, narrowing.values.map(v => v.value)).flatMap(k => { const t = tabByKey.get(k); return t ? [t] : []; });

    return <Stack style={{overflow: 'hidden', borderWidth: '1px 0px 0px 0px', borderStyle: 'solid', borderColor: "#035ca1", paddingTop: 5}} grow>
                {!!comparisonContext.streamId &&
                    <Stack disableShrink tokens={{childrenGap: 3}}>
                        <div style={{ display: 'grid', gridTemplateColumns: 'auto auto 1fr', columnGap: 0, rowGap: 2, alignItems: 'end', width: '100%' }}>
                            <Stack verticalAlign="center" style={{ gridRow: 1, gridColumn: 1, paddingRight: 8 }}>
                                <StreamSelector streams={availableStreams} selected={comparisonContext.streamId}
                                    onClick={(stream) => {
                                        comparisonContext.setStreamId(stream);
                                        comparisonContext.setPhaseStatus(undefined);
                                        comparisonContext.setTestSesssionId(undefined);
                                        comparisonContext.jobParams = undefined;
                                    }}/>
                            </Stack>
                            <Stack horizontal verticalAlign="end" style={{ position: 'fixed', left: 'anchor(--compare-meta-values left)', bottom: 'anchor(--compare-meta-values top)', paddingLeft: 1 }}>
                                {narrowing.values.map(v => <MetaValueChip key={v.value} value={v.value}
                                    color={forkColors.get(v.value, "60")} barColor={forkColors.get(v.value)} filtered={v.filtered}
                                    dimmed={v.matchCount === 0 && !v.filtered}
                                    width={CHIP_UNIT * forkCount(v.value)}
                                    onClick={() => setNarrowFilter(f => toggleNarrowValue(f, narrowing.forkingKey!, v.value))} />)}
                            </Stack>
                            <Stack horizontal verticalAlign="end" style={{ gridRow: 1, gridColumn: 3, paddingLeft: 8, marginBottom: -2 }}>
                                <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 12 }} grow>
                                    {narrowing.before.length > 0 &&
                                        <Stack horizontal>
                                            {narrowing.before.map((b, i) => <MetaValueChip key={`${b.metaKey}:${b.value}`} value={b.value}
                                                color={forkColors.get(b.value, "60")} barColor={forkColors.get(b.value)} filtered={!!narrowFilter.get(b.metaKey)?.has(b.value)}
                                                chevron={i < narrowing.before.length - 1}
                                                onClick={() => setNarrowFilter(f => widenFrom(f, narrowing.before, b.metaKey))} />)}
                                        </Stack>
                                    }
                                </Stack>
                                <Stack horizontalAlign="end" verticalAlign="center">
                                    <FontIcon
                                        style={{ fontSize: 13, cursor: "pointer", padding: 5 }}
                                        title="Close Comparison View"
                                        iconName={"Cancel"}
                                        onClick={onDismiss}
                                    />
                                </Stack>
                            </Stack>
                            <Text style={{ gridRow: 2, gridColumn: 1, alignSelf: 'center', fontSize: 11, opacity: 0.7, paddingRight: 6, whiteSpace: 'nowrap' }}>Compare with</Text>
                            <div style={{ gridRow: 2, gridColumn: 2, anchorName: '--compare-meta-values' }}>
                                <MetaTabStrip style={{ background: dashboard.darktheme ? '#ffffff0f' : '#ffffff', border: `1px solid ${dashboard.darktheme ? '#ffffff1f' : '#0000001f'}`, borderRadius: 2 }}
                                    items={orderedTabs.map(t => {
                                        const issue = knownIssues.get(t.key);
                                        return {
                                            key: t.key,
                                            selected: t.selected,
                                            title: t.title,
                                            dimmed: !narrowing.matchingKeys.includes(t.key),
                                            content: <div style={{ position: 'relative', width: '100%', height: '100%', display: 'flex', flexDirection: 'column', alignItems: 'center' }}>
                                                {!!issue && <KnownTestIssueHoverCard issue={issue} streamId={comparisonContext.streamId} triggerStyle={{ height: 24, width: 20, top: -2, left: -2 }}
                                                    trackerHref={getTrackerUrl({ testId: test.id, issueKey: issue.key, sessionId: handler.getSearchParam('session') as string | undefined, envKey: t.key, envStreamId: comparisonContext.streamId })}
                                                    onOpenTracker={() => {
                                                        handler.setSearchParam(ISSUES_PARAM, test.id);
                                                        handler.setSearchParam(ISSUE_PARAM, issue.key);
                                                        if (comparisonContext.streamId) {
                                                            handler.setSearchParam(ENV_PARAM, t.key);
                                                            handler.setSearchParam(ENV_STREAM_PARAM, comparisonContext.streamId);
                                                        }
                                                    }} />}
                                                <FontIcon iconName="Square" style={{ fontSize: 12, color: t.outcomeColor }} />
                                                {t.current && <div title="above session" style={{ position: 'absolute', top: -2, left: -2, right: -2, height: 1, background: hordeTheme.semanticColors.bodyText }} />}
                                                {!!t.fingerprint && <Text style={{ fontSize: 8, fontWeight: 800, color: t.outcomeColor, position: 'absolute', bottom: 0, right: 0, lineHeight: '8px', userSelect: 'none' }}>{fingerprintTag(t.fingerprint)}</Text>}
                                                {!!issue && <FontIcon style={{ fontSize: 8, color: testIssueColor(), position: 'absolute', top: -1, left: -1 }} iconName="StatusCircleOuter" />}
                                            </div>
                                        };
                                    })}
                                    onHover={setHoveredKey} onClick={(key) => selectMeta(key)} />
                            </div>
                            <Stack horizontal tokens={{childrenGap: 8}} verticalAlign="center" style={{ gridRow: 2, gridColumn: 3, alignSelf: 'center', paddingLeft: 8 }}>
                                {!!shownEntry &&
                                    <Stack horizontal>
                                        {shownValues.map(([k, v], i) => <MetaValueChip key={k} value={v}
                                            color={forkColors.get(v, "60")} barColor={forkColors.get(v)} filtered={!!narrowFilter.get(k)?.has(v)}
                                            chevron={i < shownValues.length - 1}
                                            onClick={() => setNarrowFilter(f => toggleNarrowValue(f, k, v))} />)}
                                    </Stack>
                                }
                                {!!comparisonContext.testSessionId && !!comparisonContext.phaseStatus?.testSession &&
                                    <Stack horizontal tokens={{childrenGap: 8}} verticalAlign="center">
                                        <ChangeButton job={comparisonContext.jobParams?.job} rangeCL={comparisonContext.jobParams?.rangeCL} />
                                        <Link href={`/job/${comparisonContext.jobParams?.job?.id}?step=${comparisonContext.jobParams?.step?.id}`} target="_blank"><Text style={{ fontSize: 12, whiteSpace: 'nowrap', color: hordeTheme.semanticColors.link }}>View Job</Text></Link>
                                    </Stack>
                                }
                            </Stack>
                        </div>
                        {!!comparisonContext.metaKey && !!selectedMeta &&
                            <Stack style={{ paddingLeft: 3 }} horizontal verticalAlign="end">
                                <Stack style={{ marginLeft: 30, marginBottom: 18, width: 10, cursor: "default" }} title="History">
                                    <FontIcon style={{ fontSize: 15 }} iconName="Timeline"/>
                                </Stack>
                                <PhaseHistoryGraphWidget
                                    test={test}
                                    streamId={comparisonContext.streamId}
                                    phaseKey={phaseKey}
                                    sessionId={comparisonContext.phaseStatus?.session?.id}
                                    meta={selectedMeta}
                                    onClick={onClickItem}
                                    handler={handler}
                                    reverse={isFromGridView}
                                />
                                <Stack grow horizontalAlign="end" style={{ marginBottom: 16, marginRight: 16}}>
                                    <FontIcon
                                        style={{ fontSize: 15, cursor: "pointer" , backgroundColor: "#035ca1", borderRadius: 4, padding: 7, color: 'white' }}
                                        title="Switch Comparison Source"
                                        iconName={"SwitcherStartEnd"}
                                        onClick={onClickSwap}
                                    />
                                </Stack>
                            </Stack>
                        }
                    </Stack>
                }
                {!!comparisonContext.testSessionId && !!comparisonContext.phaseStatus &&
                    <PhaseEventsPane phase={comparisonContext.phaseStatus}/>
                }
                {!comparisonContext.phaseStatus && (comparisonContext.isLoadingPhase || handler.queryLoading) &&
                    <Stack horizontalAlign='center' style={{ padding: 12}} grow>
                        <Spinner size={SpinnerSize.medium} />
                    </Stack>
                }
                {!comparisonContext.isLoadingPhase && !handler.queryLoading && !options.length &&  <Stack horizontalAlign='center' style={{ padding: 12}} grow><Text>No phase matched in session history</Text></Stack>}
            </Stack>
});
