import { getHordeTheme } from "horde/styles/theme";
import { getJobParams, PhaseComparisonContext } from "./phaseCompare";
import { MetadataRef, PhaseSessionResult, TestDataHandler, TestNameRef } from "./testData";
import { observer } from "mobx-react-lite";
import { useCallback, useEffect, useMemo } from "react";
import { ComboBox, FontIcon, IComboBoxOption, Link, Spinner, SpinnerSize, Stack, Text } from "@fluentui/react";
import { getPhaseSessionStatusColor, PhaseHistoryGraphWidget } from "./testAutomationCommon";
import { projectStore } from "horde/backend/ProjectStore";
import { ChangeButton } from "horde/components/ChangeButton";
import { PhaseEventsPane } from "./testAutomationEvents";

export const comparisonContext = new PhaseComparisonContext();

const onClickItem = (session: PhaseSessionResult) => {
    comparisonContext.setTestSesssionId(session.sessionId);
    comparisonContext.setPhaseStatus(undefined);
}

export const PhaseComparisonPane: React.FC<{ test: TestNameRef, meta?: MetadataRef, phaseKey: string, streamId?: string, focusedSessionId?: string, handler: TestDataHandler, onDismiss: () => void }> = observer(({test, meta, phaseKey, streamId, focusedSessionId, handler, onDismiss}) => {
    const hordeTheme = getHordeTheme();

    comparisonContext.subscribe();
    handler.subscribeToPhaseQueryLoading();
    handler.subscribeToSubPhaseQueryLoading();

    const phaseSessionMetaStatus = useMemo(
        () => new Map(handler.selectedStatusStream?.tests.get(test)?.sessions.entries().filter(([_, status]) => status.phaseHistories.get(phaseKey)?.length ?? 0 > 0))
        , [test, phaseKey, handler.phaseQueryLoading, handler.subPhaseQueryLoading]);
    const commonMetaKeys =  useMemo(
        () => phaseSessionMetaStatus.size === 1 ? [] : MetadataRef.identifyCommonKeys(phaseSessionMetaStatus.keys().toArray())
        , [test, phaseKey, handler.phaseQueryLoading, handler.subPhaseQueryLoading]);
    const metas = useMemo(
        () => new Map(
            phaseSessionMetaStatus.entries().map<[string, {ref: MetadataRef, session: PhaseSessionResult}]>(
                ([meta, status]) => [meta.getValuesExcept(commonMetaKeys).join(' / '), {ref: meta, session: status.phaseHistories.get(phaseKey)![0]}]
            )
        )
        , [test, phaseKey, handler.phaseQueryLoading, handler.subPhaseQueryLoading]);
    const options: IComboBoxOption[] = useMemo(
        () => metas.keys().toArray().sort((a, b) => a.localeCompare(b)).map(key => ({key: key.toLowerCase(), text: key, data: metas.get(key)}))
        , [test, phaseKey, handler.phaseQueryLoading, handler.subPhaseQueryLoading]);

    const onRenderOption = useCallback((item: IComboBoxOption) => {
        if (!item) return <div/>;
        const color = getPhaseSessionStatusColor(item.data.session);
        return <Stack style={{ paddingLeft: 4 }}>
                    <Stack horizontal tokens={{ childrenGap: 8 }}>
                        <FontIcon style={{ fontSize: 12, color: color }} iconName="Square" />
                        <Text style={{ fontSize: 11, fontStyle: item.data!.ref === meta ? 'italic' : 'normal' }}>{item.text}</Text>
                    </Stack>
                </Stack>
    }, [meta]);

    const onClickSwap = useCallback(() => {
        const compareTestDataId = comparisonContext.phaseStatus?.testSession?.testDataId;
        if (!!compareTestDataId && !!meta) {
            const selectedMetaHistory = handler.selectedStatusStream?.tests.get(test)?.sessions.get(meta)?.getPhaseSessions(phaseKey);
            const focusedSession = selectedMetaHistory?.find(s => s.id === focusedSessionId);
            if (focusedSession) {
                comparisonContext.setMetaKey(meta.getValuesExcept(commonMetaKeys).join(' / ').toLowerCase());
                comparisonContext.setTestSesssionId(focusedSession.sessionId);
                comparisonContext.setPhaseStatus(undefined);
                handler.setSearchParam('session', compareTestDataId);
                return;
            }
        }
    }, [test, meta, phaseKey, focusedSessionId])

    const autoSelectSession = useCallback(() => {
        const selectedMeta = options.find(o => o.key === comparisonContext.metaKey)!.data!.ref as MetadataRef;
        const selectedMetaHistory = handler.selectedStatusStream?.tests.get(test)?.sessions.get(selectedMeta)?.getPhaseSessions(phaseKey);
        if (!!selectedMetaHistory && selectedMetaHistory.length > 0) {
            // select matching commit Id
            if (!!comparisonContext.commitId) {
                const commitIndex = selectedMetaHistory.findIndex(s => s.commitId === comparisonContext.commitId);
                if (commitIndex !== -1) {
                    comparisonContext.setTestSesssionId(selectedMetaHistory[commitIndex].sessionId);
                    comparisonContext.setPhaseStatus(undefined);
                    return;
                }
            }
            // select latest
            comparisonContext.setTestSesssionId(selectedMetaHistory[0].sessionId)
            return;
        }
        comparisonContext.setTestSesssionId(undefined);
    }, [test, phaseKey, options]);

    useEffect(() => {
        if (comparisonContext.testSessionId && comparisonContext.metaKey && !comparisonContext.phaseStatus && !comparisonContext.isLoadingPhase) {
            const meta = options.find(o => o.key === comparisonContext.metaKey)?.data.ref;
            const metaStatus = handler.getStatusStream(streamId!)?.tests.get(test)?.sessions.get(meta);
            const testSession = metaStatus?.history.find(s => s.id === comparisonContext.testSessionId);
            if (!!testSession?.testDataId) {
                comparisonContext.setLoadingPhase(true);
                handler.queryTestData(testSession.testDataId).then(
                    test => {
                        if (!!test) {
                            comparisonContext.jobParams = getJobParams(test, handler);
                            comparisonContext.commitId = test.commitId;
                            const phase = test.phases.find(p => p.key === phaseKey);
                            if (!!phase) {
                                handler.queryPhase(phase, streamId!, true).then(() => comparisonContext.setPhaseStatus(phase));
                            }
                        }
                    });
            }
        }
    }, [comparisonContext.updated, options]);

    useEffect(() => {
        // auto selection
        if (!!comparisonContext.metaKey) {
            if (!options.find(o => o.key === comparisonContext.metaKey)) {
                // invalid meta key
                comparisonContext.reset();
                comparisonContext.setEnable();
            }
        }
        if (!!meta && !comparisonContext.metaKey) {
            const selectedMetaKey = meta.getValuesExcept(commonMetaKeys).join(' / ');
            if (metas.has(selectedMetaKey)) {
                comparisonContext.setMetaKey(selectedMetaKey.toLowerCase());
            }
        }
        if (!!comparisonContext.metaKey) {
            const selectedMeta = options.find(o => o.key === comparisonContext.metaKey)!.data!.ref as MetadataRef;
            const selectedMetaHistory = handler.selectedStatusStream?.tests.get(test)?.sessions.get(selectedMeta)?.getPhaseSessions(phaseKey);
            if (!!selectedMetaHistory && selectedMetaHistory.length > 0) {
                if (!!comparisonContext.commitId) {
                    // get matching commit
                    const commitIndex = selectedMetaHistory.findIndex(s => s.commitId === comparisonContext.commitId);
                    if (commitIndex !== -1) {
                        comparisonContext.setTestSesssionId(selectedMetaHistory[commitIndex].sessionId)
                        comparisonContext.setPhaseStatus(undefined);
                        return;
                    }
                }
                if (!!focusedSessionId) {
                    const focusedIndex = selectedMetaHistory.findIndex(s => s.id === focusedSessionId);
                    if (focusedIndex !== -1) {
                        const errorFingerPrint = selectedMetaHistory[focusedIndex].errorFingerprint;
                        if (!!errorFingerPrint) {
                            // get previous error
                            const previousErrorIndex = selectedMetaHistory.findIndex(s => s.errorFingerprint !== errorFingerPrint);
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
    }, [meta, test, phaseKey, focusedSessionId, options])

    const selectedMeta = !!comparisonContext.metaKey ? options.find(o => o.key === comparisonContext.metaKey)?.data?.ref as MetadataRef : undefined;

    return <Stack style={{overflow: 'hidden', borderWidth: '1px 0px 0px 0px', borderStyle: 'solid', borderColor: "#035ca1", paddingTop: 5}} grow>
                {!!streamId &&
                    <Stack disableShrink tokens={{childrenGap: 3}}>
                        <Stack horizontal verticalAlign="center">
                            <ComboBox styles={{ root: { width: 210, height: 22, fontSize: 12, marginRight: 9 }, input: {color: hordeTheme.semanticColors.link, fontWeight: 600} }} placeholder={"Compare with"} allowFreeform={true} autoComplete="on" disabled={!options.length}                                
                                selectedKey={comparisonContext.metaKey}
                                onChange={(_1, option, _2, value) => {
                                    let selectedKey = option?.key as string;
                                    if (value) {
                                        // find first partial match
                                        const lowerCaseValue = value.toLowerCase();
                                        selectedKey = options.find(o => (o.key as string).includes(lowerCaseValue))?.key as string;
                                    }
                                    comparisonContext.setMetaKey(selectedKey);
                                    comparisonContext.setPhaseStatus(undefined);
                                    comparisonContext.jobParams = undefined;
                                    autoSelectSession();
                                }}
                                options={options}
                                onRenderOption={onRenderOption}
                            />

                            {!!comparisonContext.testSessionId && !!comparisonContext.phaseStatus?.testSession && 
                                <Stack style={{ paddingLeft: 8 }} horizontal tokens={{childrenGap: 8}} verticalAlign="center">
                                    <Text>{projectStore.streamById(comparisonContext.phaseStatus.testSession.streamId)?.fullname ?? comparisonContext.phaseStatus.testSession.streamId}</Text>
                                    <ChangeButton job={comparisonContext.jobParams?.job} rangeCL={comparisonContext.jobParams?.rangeCL} />
                                    <Link href={`/job/${comparisonContext.jobParams?.job?.id}?step=${comparisonContext.jobParams?.step?.id}`} target="_blank"><Text style={{ fontSize: 12, color: hordeTheme.semanticColors.link }}>View Job</Text></Link>
                                </Stack>
                            }

                            <Stack grow horizontalAlign="end">
                                <FontIcon
                                    style={{ fontSize: 13, cursor: "pointer", padding: 5 }}
                                    title="Close Comparison View"
                                    iconName={"Cancel"}
                                    onClick={onDismiss}
                                />
                            </Stack>
                        </Stack>
                        {!!comparisonContext.metaKey && !!selectedMeta &&
                            <Stack style={{ paddingLeft: 3 }} horizontal verticalAlign="end">
                                <Stack style={{ marginLeft: 30, marginBottom: 18, width: 10, cursor: "default" }} title="History">
                                    <FontIcon style={{ fontSize: 15 }} iconName={"History"}/>
                                </Stack>
                                <PhaseHistoryGraphWidget
                                    test={test}
                                    streamId={streamId}
                                    phaseKey={phaseKey}
                                    sessionId={comparisonContext.phaseStatus?.session?.id}
                                    meta={selectedMeta}
                                    onClick={onClickItem}
                                    handler={handler}
                                />
                                <Stack grow horizontalAlign="end" style={{ marginBottom: 16, marginRight: 16}}>
                                    <FontIcon
                                        style={{ fontSize: 15, cursor: "pointer" , backgroundColor: "#035ca1", borderRadius: 4, padding: 7, color: 'white' }}
                                        title="Toggle Comparison View"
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
                {!!comparisonContext.testSessionId && !comparisonContext.phaseStatus && comparisonContext.isLoadingPhase &&
                    <Stack horizontalAlign='center' style={{ padding: 12}} grow>
                        <Spinner size={SpinnerSize.medium} />
                    </Stack>
                }
                {!options.length &&  <Stack horizontalAlign='center' style={{ padding: 12}} grow><Text>No phase matched in session history</Text></Stack>}
            </Stack>
});
