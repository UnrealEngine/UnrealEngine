// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Callout, DefaultButton, FontIcon, IconButton, mergeStyles, mergeStyleSets, Modal, Stack, Text, HoverCard, HoverCardType, IPlainCardProps, DirectionalHint, Spinner, SpinnerSize, IComboBoxOption, Link } from "@fluentui/react";
import { useState, useEffect, useCallback, useRef, Fragment } from "react";
import { observer } from "mobx-react-lite";
import { TestDataHandler, TestNameRef, MetadataRef, TestMetaStatus, TestSessionStatus, TestSessionResult, TestStatus, TestTagRef } from "./testData";
import { TestNameHoverCard } from "./testNameHoverCard";
import { TestOutcome } from './api';
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { getShortNiceTime } from "horde/base/utilities/timeUtils";
import { getHordeStyling } from "horde/styles/Styles";
import { projectStore } from 'horde/backend/ProjectStore';
import { SessionStatusBar, SessionValues, StatusBar, StatusBarStack, MultiOptionChooser, getTestSessionStatusColor, getStatusColors, statusTexts, catastrophicText, failuresText, SameNameMetaMask, StreamSelector, styles, TestViewType, testViewIcons, PhaseViewLink } from "./testAutomationCommon";
import { getSessionHref, handleLinkClick } from "./testAutomationLinks";
import { firstFailurePhase, sortFailingChips, type FailureLink } from "./failureChips";
import { isFromToday, outcomeRank, worstSession } from "./resultFreshness";
import { TestHistoryGraph } from "./testHistoryGraph";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { issueStyles } from "./testAutomationIssueContext";
import { testIssueHandler } from "./testIssue";
import { testIssueColor } from "./testAutomationIssueList";

type SessionCallback = (session: TestSessionResult, phaseKey?: string) => void;
type HistorySessionCallback = (test: TestNameRef, onClick: SessionCallback) => void;

export const TestHistoryGraphWidget: React.FC<{ test: TestNameRef, stream: string, handler: TestDataHandler, onClick: SessionCallback, commonMetaKeys?: string[], selectedMetaKeys?: string[]}> = ({ test, stream, handler, onClick, commonMetaKeys, selectedMetaKeys }) => {
    const [container, setContainer] = useState<HTMLDivElement | null>(null);
    const [state, setState] = useState<{ graph?: TestHistoryGraph }>({});

    useEffect(() => {
        const graph = new TestHistoryGraph(test, stream, handler, commonMetaKeys, onClick);
        setState({ graph: graph });
        return () => graph.cleanupCallback();
    }, [commonMetaKeys]);

    useEffect(() => {
        // refresh on meta selection update
        container && state.graph?.render(container, true, selectedMetaKeys);
    }, [selectedMetaKeys])

    if (!state.graph) {
        return null;
    }

    if (container) {
        try {
            state.graph?.render(container, false, selectedMetaKeys);
        } catch (err) {
            console.error(err);
        }
    }

    const { hordeClasses } = getHordeStyling();
    const graph_container_id = `test_history_graph_container_${test.id}_${stream}`;

    return <Stack className={hordeClasses.horde}>
                <Stack style={{ paddingLeft: 8, paddingTop: 8 }}>
                    <div id={graph_container_id} className="horde-no-darktheme" style={{ userSelect: "none", position: "relative" }} ref={(ref: HTMLDivElement) => setContainer(ref)}/>
                </Stack>
            </Stack>
}

// the saved compare stream, only if it still has this test
export const getRestoredCompareStream = (handler: TestDataHandler, test: TestNameRef, current: string): string | undefined => {
    const saved = userStorage.getItem(StoreKey.HistoryToCompare, () => undefined);
    return !!saved && saved !== current && handler.getStreamsWithTest(test).includes(saved) ? saved : undefined;
}

export const TestHistoryView: React.FC<{ test: TestNameRef, handler: TestDataHandler, onClick: SessionCallback  }> = observer(({ test, handler, onClick }) => {

    const { hordeClasses } = getHordeStyling();
    const [streams, setStreams] = useState<{current: string, toCompare?: string}>({current: handler.stream!, toCompare: getRestoredCompareStream(handler, test, handler.stream!)});
    const [selectedMeta, setSelectedMeta] = useState<Set<string>>(new Set());

    handler.subscribeToSubQueryLoading();

    // this view is always scoped to one test, fetch just its history rather than the whole stream
    useEffect(() => {
        handler.queryTestSessions(test, streams.current, true).catch((reason) => console.error(reason));
    }, [test, streams.current]);

    // load the compare stream restored from user storage
    useEffect(() => {
        if (!!streams.toCompare && streams.toCompare !== streams.current) {
            handler.queryTestSessions(test, streams.toCompare, true).catch((reason) => console.error(reason));
        }
    }, [test]);

    const onClickStream = useCallback((targetStream: string) => {
        setStreams(prev => ({...prev, toCompare: undefined}));
        handler.queryTestSessions(test, targetStream, true)
            .catch((reason) => console.error(reason))
            .finally(() => {
                setStreams(prev => ({...prev, toCompare: targetStream}));
                userStorage.setItem(StoreKey.HistoryToCompare, targetStream);
            });
    }, [test]);

    const availableStreams = handler.getStreamsWithTest(test).filter((s) => s !== streams.current);

    // collecting metadata
    let metadataSet = new Set(handler.getStatusStream(streams.current)!.tests.get(test)!.getMetadata());
    if (!!streams.toCompare) {
        const toCompareMetadataList = handler.getStatusStream(streams.toCompare!)?.tests.get(test)?.getMetadata();
        if (!!toCompareMetadataList) {
            metadataSet = metadataSet.union(new Set(toCompareMetadataList!));
        }
    }

    const commonMetaKeys = MetadataRef.identifyCommonKeys(metadataSet.values().toArray());
    const commonMetaValues = metadataSet.values().next().value?.getCommonValues(commonMetaKeys).join(" / ");

    const filteredMetadata = new Set(handler.filteredMetadata);
    const metaOptions: IComboBoxOption[] = metadataSet.keys()
        .filter(meta => filteredMetadata.has(meta))
        .map((meta) => ({key: meta.id, text: meta.getValuesExcept(commonMetaKeys).join(' / ')}))
        .toArray().sort((a, b) => a.text.localeCompare(b.text));

    const streamViews = (!!availableStreams.length? [streams.current, streams.toCompare] : [streams.current]).map(stream => {

        const streamName = projectStore.streamById(stream)?.fullname ?? stream;

        const status = stream && handler.getStatusStream(stream)?.tests.get(test);

        return <Stack key={`test_history_view_${stream}_${test.id}`}>
                { !!stream &&
                    <Stack style={{width: 200}}>
                        { stream === streams.current &&
                            <Stack style={styles.streamBadge} horizontalAlign="center">
                                <Text variant="small">{streamName}</Text>
                            </Stack>
                        }
                        { stream !== streams.current &&
                            <StreamSelector streams={availableStreams} selected={streams.toCompare} onClick={onClickStream} />
                        }
                    </Stack>
                }
                { !!status &&
                    <Stack style={{ paddingTop: 4 }}>
                        <TestHistoryGraphWidget test={test} stream={stream} commonMetaKeys={commonMetaKeys} selectedMetaKeys={selectedMeta.size? selectedMeta.keys().toArray() : undefined} handler={handler} onClick={onClick} />
                    </Stack>
                }
                { !status && !!stream &&
                    <Stack horizontalAlign='center' style={{ padding: 4 }}>
                        <Text style={{ fontSize: 12 }}>No Results</Text>
                    </Stack>
                }
            </Stack>
    });

    let name = test.name;
    if (commonMetaValues) {
        name += ` - ${commonMetaValues}`
    }

    return <Stack>
            <Stack className={hordeClasses.raised}>
                <Stack>
                    <Stack horizontal tokens={{childrenGap: 10}}>
                        <Stack>
                            <Text style={{ fontFamily: "Horde Open Sans Semibold" }} variant='medium'>{name}</Text>
                        </Stack>
                        <TestNameHoverCard test={test} handler={handler} hint="Click to open the Test Health view"><Link style={{padding: '0px 5px'}} aria-label="open test health view" onClick={() => {
                                handler.setSearchParam('view', TestViewType.Health);
                                handler.setSearchParam('health', test.id);
                            }}>
                            <FontIcon iconName={testViewIcons.get(TestViewType.Health)} style={{fontSize: 15, paddingRight: 4}} />
                        </Link></TestNameHoverCard>
                    </Stack>
                </Stack>
                <Stack horizontal tokens={{childrenGap: 15}} style={{ paddingBottom: 12, paddingTop: 5 }}>
                    <Stack style={{ width: 170 }}>
                        <MultiOptionChooser style={{height: 24, fontSize: 11}} placeholder="Filter by environments"
                            options={metaOptions} initialSelection={selectedMeta.keys().toArray()} disabled={metaOptions.length <= 1}
                            updateKeys={(keys) => setSelectedMeta(new Set(keys))} />
                    </Stack>
                </Stack>
                <Stack style={{ paddingLeft: 12 }} tokens={{ childrenGap: 4 }}>
                    {streamViews}
                    {!handler.subQueryLoading && !streams.toCompare &&
                        <Stack style={{width: 200, margin: 0}}>
                            <StreamSelector streams={availableStreams} selected={streams.toCompare} onClick={onClickStream} />
                        </Stack>
                    }
                </Stack>
                {handler.subQueryLoading &&
                    <Stack horizontalAlign='center' horizontal style={{...styles.streamBadge, marginLeft: 12, cursor: 'default' }} tokens={{ childrenGap: 10 }}>
                        <Text style={{ fontSize: 12 }}>Loading Data</Text>
                        <Spinner size={SpinnerSize.small} />
                    </Stack>
                }
            </Stack>
        </Stack>
});

const TestHistoryModal: React.FC<{ test: TestNameRef, handler: TestDataHandler, onDismiss: () => void, onDetailsClick: (test: TestSessionResult) => void }> = ({ test, handler, onDismiss, onDetailsClick }) => {
    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 1134, hasBeenOpened: false, top: "80px", position: "absolute" } }} onDismiss={() => onDismiss()} >
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack><Text style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>{`${test.name} History`}</Text></Stack>
                    <Stack grow />
                    <Stack style={{ paddingBottom: 4 }}>
                        <IconButton
                            iconProps={{ iconName: 'Cancel' }}
                            ariaLabel="Close popup modal"
                            onClick={() => { onDismiss(); }}
                        />
                    </Stack>
                </Stack>
                <Stack tokens={{ childrenGap: 40 }} style={{ padding: 8, overflow: "auto", maxHeight: 'calc(100vh - 200px)'} }>
                    <TestHistoryView test={test} handler={handler} onClick={onDetailsClick} />
                </Stack>
            </Stack>
        </Modal>
}

// px between the cue border and the outcome background
const CHIP_GAP = 3;
// percent of the outcome colour in the chip background
const OUTCOME_TINT = 30;

// hover highlight for clickable chips; mergeStyles memoizes the generated class
const getHoverClass = (): string =>
    mergeStyles({ selectors: { ':hover': { filter: dashboard.darktheme ? "brightness(130%)" : "brightness(85%)" } } });

type ChipTagProps = {
    text: string, cueColor?: string, outcomeColor?: string, title?: string, onClick?: (viaKeyboard: boolean) => void, style?: React.CSSProperties,
    chipRef?: (el: HTMLElement | null) => void, onMouseEnter?: () => void, onMouseLeave?: () => void, href?: string, outcomeTint?: number
};

export const ChipTag: React.FC<ChipTagProps> = observer(({ text, cueColor, outcomeColor, title, onClick, style, chipRef, onMouseEnter, onMouseLeave, href, outcomeTint = OUTCOME_TINT }) => {
    // left border = new/known cue, tinted background = outcome, with a gap between them
    const tone: React.CSSProperties = {
        ...(cueColor ? { borderColor: cueColor } : {}),
        ...(outcomeColor ? { backgroundColor: 'transparent', backgroundImage: `linear-gradient(to right, transparent ${CHIP_GAP}px, color-mix(in srgb, ${outcomeColor} ${outcomeTint}%, transparent) ${CHIP_GAP}px)` } : {})
    };
    if (href) {
        return <a ref={chipRef} className={onClick ? mergeStyles(issueStyles.linkTagSmall, getHoverClass()) : mergeStyles(issueStyles.linkTagSmall)} title={title}
            style={{ fontSize: 11, padding: outcomeColor ? `1px 5px 1px ${5 + CHIP_GAP}px` : "1px 5px", cursor: "pointer", whiteSpace: 'nowrap', userSelect: 'none', ...tone, ...style, color: 'inherit', textDecoration: 'none' }}
            onMouseEnter={onMouseEnter} onMouseLeave={onMouseLeave} href={href}
            onClick={onClick ? (ev) => handleLinkClick(ev, () => onClick(false)) : (ev) => ev.stopPropagation()}
            onKeyDown={onClick ? (ev) => { if (ev.key === " ") { ev.preventDefault(); ev.stopPropagation(); onClick(true); } } : undefined}><span className="text">{text}</span></a>;
    }
    return <span ref={chipRef} className={onClick ? mergeStyles(issueStyles.linkTagSmall, getHoverClass()) : mergeStyles(issueStyles.linkTagSmall)} title={title}
        role={onClick ? "button" : undefined} tabIndex={onClick ? 0 : undefined}
        style={{ fontSize: 11, padding: outcomeColor ? `1px 5px 1px ${5 + CHIP_GAP}px` : "1px 5px", cursor: onClick ? "pointer" : "default", whiteSpace: 'nowrap', userSelect: 'none', ...tone, ...style }}
        onMouseEnter={onMouseEnter} onMouseLeave={onMouseLeave}
        onClick={onClick ? (ev) => { ev.stopPropagation(); onClick(false); } : undefined}
        onKeyDown={onClick ? (ev) => {
            if (ev.key === "Enter" || ev.key === " ") {
                ev.preventDefault();
                ev.stopPropagation();
                onClick(true);
            }
        } : undefined}><span className="text">{text}</span></span>;
});

type OverflowItem = { key: string, label: string, detail: string, cueColor?: string, outcomeColor: string, outcomeTint?: number, onClick: () => void, href?: string };

// "+N" chip expanding on hover (or Enter) into a list of chips
export const OverflowChip: React.FC<{ text: string, cueColor?: string, outcomeColor: string, outcomeTint?: number, items: OverflowItem[] }> = ({ text, cueColor, outcomeColor, outcomeTint, items }) => {
    const [target, setTarget] = useState<HTMLElement | null>(null);
    // a keyboard-opened list is not closed by the mouse leaving
    const [mode, setMode] = useState<"closed" | "hover" | "keyboard">("closed");
    const closeTimer = useRef<number | undefined>();

    useEffect(() => () => window.clearTimeout(closeTimer.current), []);

    const show = () => { window.clearTimeout(closeTimer.current); setMode(m => m === "keyboard" ? m : "hover"); };
    const hide = () => { window.clearTimeout(closeTimer.current); closeTimer.current = window.setTimeout(() => setMode(m => m === "hover" ? "closed" : m), 150); };
    const close = () => { window.clearTimeout(closeTimer.current); setMode("closed"); };

    return <>
        <ChipTag chipRef={setTarget} text={text} cueColor={cueColor} outcomeColor={outcomeColor} outcomeTint={outcomeTint} onMouseEnter={show} onMouseLeave={hide}
            onClick={(viaKeyboard) => { if (!viaKeyboard) { show(); } else if (mode === "keyboard") { close(); } else { window.clearTimeout(closeTimer.current); setMode("keyboard"); } }} />
        {mode !== "closed" && target &&
            // events bubble through the portal to the parent row, so stop them here
            <Callout key={mode} target={target} onDismiss={close} setInitialFocus={mode === "keyboard"} directionalHint={DirectionalHint.rightTopEdge} directionalHintFixed isBeakVisible={false} gapSpace={0}
                onMouseEnter={show} onMouseLeave={hide} onClick={(ev) => ev.stopPropagation()}>
                {/* theme scrollbar colours target Stack descendants; the callout has no Stack above this one */}
                <Stack>
                    <Stack style={{ padding: 8, maxWidth: 400, maxHeight: 300, overflowY: 'auto' }} tokens={{ childrenGap: 4 }}>
                        {items.map((item, index) =>
                            <ChipTag key={`${index}_${item.key}`} text={item.label} cueColor={item.cueColor} outcomeColor={item.outcomeColor} outcomeTint={item.outcomeTint} title={item.detail} style={{ alignSelf: 'flex-start' }}
                                onClick={() => { close(); item.onClick(); }} href={item.href} />
                        )}
                    </Stack>
                </Stack>
            </Callout>
        }
    </>;
}

// half of the compact issue chip, split vertically: new on top, known at the bottom
export const IssueHalf: React.FC<{ count: number, color?: string }> = ({ count, color }) =>
    <Stack horizontalAlign="center" verticalAlign="center"
        style={{ height: 13, backgroundColor: count > 0 ? color : (dashboard.darktheme ? "#ffffff0f" : "#0000000f") }}>
        <Text style={{ fontSize: 10, lineHeight: 13, fontWeight: 600, color: count > 0 ? (dashboard.darktheme ? "#ffffffe0" : "#ffffff") : undefined, opacity: count > 0 ? 1 : 0.5 }}>{count}</Text>
    </Stack>;

const MAX_FAILING_CHIPS = 3;
const MIN_DAYS_BEHIND_CALLOUT = 2;
// row info width puts the expanded bars in the same column as the overall bar
const SUMMARY_ROW_INFO_WIDTH = 292;
const SUMMARY_BAR_WIDTH = 240;
const SUMMARY_BAR_HEIGHT = 10;

const TestSummaryRow: React.FC<{ test: TestNameRef, sessions: [MetadataRef, TestSessionResult][], maskMetaString: string | undefined, handler: TestDataHandler, onDetailsClick: SessionCallback, onHistoryClick: HistorySessionCallback }> = observer(({ test, sessions, maskMetaString, handler, onDetailsClick, onHistoryClick }) => {
    const [expanded, setExpanded] = useState(userStorage.getItem(StoreKey.SummaryExpandedCards, () => new Map<string, boolean>()).get(test.id) ?? false);

    const expandCard = useCallback((bExpand) => {
        userStorage.getItem(StoreKey.SummaryExpandedCards).set(test.id, bExpand);
        userStorage.save(StoreKey.SummaryExpandedCards);
        setExpanded(bExpand);
    }, [test]);
 
    const statusColors = getStatusColors();

    const styles = mergeStyleSets({
       metaitem: {
            selectors: {
                ':hover': {
                    filter: dashboard.darktheme ? "brightness(120%)" : "brightness(90%)"
                }
            }
       }
    });
 
    const colorA = dashboard.darktheme ? "#181A1B" : "#e8e8e8";
    const colorB = dashboard.darktheme ? "#242729" : "#f8f8f8";
 
    const outOfSyncColor = statusColors.get(StatusColor.Warnings)!;

    const metaElements: JSX.Element[] = [];
    const onRenderStatusCard = (session: TestSessionResult): JSX.Element => {
        return <Stack key={`test_summary_hover_${test.id}`} style={{pointerEvents: 'none'}}>
                    {SessionValues(session, {fontSize: 12, padding: '8px'})}
                </Stack>
    }
 
    let testFailed = 0;
    let testUnspecified = 0;
    let testTotal = 0;
 
    sessions.sort(([, asession], [, bsession]) => bsession.commitOrder - asession.commitOrder);
    const latestCommit = sessions.reduce((latest, [, session]) => session.commitOrder > latest.order? {order: session.commitOrder, id: session.commitId} : latest, {order: 0, id: "NA"});
 
    const commonKeys = MetadataRef.identifyCommonKeys(sessions.map(([meta,]) => meta));
    const commonMetaString  = sessions.map(([meta,]) => meta).find(() => true)?.getCommonValues(commonKeys)?.join(" / ");
 
    const failingMetas: { name: string, meta: MetadataRef, session: TestSessionResult }[] = [];
    const outOfSyncMetas: { name: string, session: TestSessionResult, daysBehind: number }[] = [];

    // unknown (missing or epoch) dates yield undefined so they never produce a bogus gap
    const getCommitTime = (session: TestSessionResult): number | undefined => {
        const time = (handler.commitIdDates.get(session.commitId) ?? session.start)?.getTime();
        return time > 0 ? time : undefined;
    };
    const todaySessions = sessions.filter(([, s]) => isFromToday(getCommitTime(s))).map(([, s]) => s);
    const bFromToday = todaySessions.length > 0;
    const latestTime = sessions.filter(([, s]) => s.commitOrder === latestCommit.order).map(([, s]) => getCommitTime(s)).find(t => !!t);

    // prefer the Platform value as row label when unique among all the test's metadata
    const allPlatformCounts = new Map<string, number>();
    sessions.forEach(([meta,]) => {
        const platform = meta.getValue("Platform");
        if (platform) allPlatformCounts.set(platform, (allPlatformCounts.get(platform) ?? 0) + 1);
    });

    sessions.forEach(([meta, session]) => {
        const metaName = meta.getValuesExcept(commonKeys).join(" / ") || (meta.getValues().findLast(() => true) ?? test.name);
        const bOutOfSync = session.commitOrder < latestCommit.order;
        const time = getCommitTime(session);
        const daysBehind = bOutOfSync && latestTime && time ? Math.max(0, Math.floor((latestTime - time) / 86400000)) : 0;
        const bShowWarning = bOutOfSync && daysBehind >= MIN_DAYS_BEHIND_CALLOUT;
        const platform = meta.getValue("Platform");
        const rowLabel = platform && allPlatformCounts.get(platform) === 1 ? platform : metaName;

        if (session.phasesFailedCount + session.phasesUnspecifiedCount > 0) {
            failingMetas.push({ name: metaName, meta: meta, session: session });
        }
        if (bOutOfSync) {
            outOfSyncMetas.push({ name: metaName, session: session, daysBehind: daysBehind });
        }

        const sessionTotalCount = session.phasesSucceededCount + session.phasesFailedCount + session.phasesUnspecifiedCount;
        testUnspecified += session.phasesUnspecifiedCount;
        testFailed += session.phasesFailedCount;
        testTotal += sessionTotalCount;
    
        const color = getTestSessionStatusColor(session);
    
        let dateString = "";
    
        let date = handler.commitIdDates.get(session.commitId);      
        if (!date) {
            date = session.start;
        }               
        if (date?.getTime() > 0) {
            dateString = getShortNiceTime(date, false, false)
        }
    
        let fontWeight: number | undefined;
        if (session.commitId === latestCommit.id) {
            fontWeight = 600;
        }
    
        const StatusCardProps: IPlainCardProps = {
            onRenderPlainCard: onRenderStatusCard,
            renderData: session,
            directionalHint: DirectionalHint.rightCenter,
            calloutProps: { isBeakVisible: true }
        }
    
        const rowKey = `test_summary_button_${session.id}`;
        const href = getSessionHref(session);
        const row = (
            <Stack className={`horde-no-darktheme ${styles.metaitem}`} style={{ cursor: "pointer", backgroundColor: metaElements.length % 2 ? colorA : colorB, paddingTop: 2, paddingBottom: 2 }}
                onClick={href ? undefined : (ev) => ev.stopPropagation()}>
                <HoverCard plainCardProps={StatusCardProps} type={HoverCardType.plain} cardOpenDelay={20} sticky={false}>
                    <Stack horizontal verticalAlign="center">
                        <Stack horizontal verticalAlign="center" style={{ minWidth: SUMMARY_ROW_INFO_WIDTH, flexShrink: 0 }}>
                            <Stack className="horde-no-darktheme" style={{ paddingLeft: 0, paddingTop: 1, paddingRight: 4 }}>
                                <FontIcon style={{ fontSize: 11, color: color }} iconName="Square" />
                            </Stack>
                            <Stack horizontal>
                                <Stack style={{ width: 163 }}>
                                    <Text variant="xSmall" style={{ fontWeight: fontWeight, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap' }} title={metaName}>{rowLabel}</Text>
                                </Stack>
                                <Stack horizontal style={{ width: 50, paddingLeft: 3 }} verticalFill verticalAlign="center" tokens={{ childrenGap: 4 }}>
                                    <Text variant="xSmall" style={{ fontWeight: fontWeight }}>{session.commitId}</Text>
                                    {isFromToday(time) && <FontIcon style={{ fontSize: 11, color: color }} iconName="FlameSolid" title="Results from today" />}
                                    {bShowWarning && <FontIcon style={{ fontSize: 11, color: outOfSyncColor }} iconName="Warning" title={`${daysBehind}d behind latest commit ${latestCommit.id}`} />}
                                </Stack>
                                <Stack style={{ width: 60 }} horizontalAlign="end">
                                    <Text variant="xSmall" style={{ fontWeight: fontWeight }}>{dateString}</Text>
                                </Stack>
                            </Stack>
                        </Stack>
                        {SessionStatusBar(session, SUMMARY_BAR_WIDTH, SUMMARY_BAR_HEIGHT)}
                    </Stack>
                </HoverCard>
            </Stack>
        );
        metaElements.push(href
            ? <PhaseViewLink key={rowKey} href={href} onNavigate={() => onDetailsClick(session)} style={{ display: 'block', textDecoration: 'none', color: 'inherit' }}>{row}</PhaseViewLink>
            : <Fragment key={rowKey}>{row}</Fragment>);
    });
 
    const testFailedFactor = Math.ceil(testFailed / (testTotal || 1) * 50) / 50;
    const testUnspecifiedFactor = Math.ceil(testUnspecified / (testTotal || 1) * 50) / 50;
    const testStack: StatusBarStack[] = [
        {
            value: testUnspecifiedFactor * 100,
            title: statusTexts.get(TestOutcome.Unspecified),
            color: statusColors.get(StatusColor.Unspecified)!,
            stripes: true
        },
        {
            value: testFailedFactor * 100,
            title: statusTexts.get(TestOutcome.Failure),
            color: statusColors.get(StatusColor.Failure)!,
            stripes: true
        }
    ]
 
    // unique failures by error fingerprint of the latest results, and the ones covered by known issues
    testIssueHandler.subscribeToIndexUpdate();
    const latestSessions = sessions.map(([, session]) => session);
    const { knownIssues, unacknowledged: unacknowledgedFingerprints } = testIssueHandler.matchLatestSessions(test.id, latestSessions);

    // chips link to the first new failure
    const unacknowledgedSet = new Set<string>(unacknowledgedFingerprints);
    const mappedFailingMetas = failingMetas.map(m => ({
        ...m,
        link: firstFailurePhase(m.session.errorFingerprints, unacknowledgedSet, m.session.phasesFailedCount + m.session.phasesUnspecifiedCount)
    }));

    // prefer the Platform value as chip label when unique among failing metadata
    const platformCounts = new Map<string, number>();
    mappedFailingMetas.forEach(m => {
        const platform = m.meta.getValue("Platform");
        if (platform) platformCounts.set(platform, (platformCounts.get(platform) ?? 0) + 1);
    });
    const getChipLabel = (m: { name: string, meta: MetadataRef }): string => {
        const platform = m.meta.getValue("Platform");
        return platform && platformCounts.get(platform) === 1 ? platform : m.name;
    };

    // new failures first, then newest results, worst outcome, label
    const sortedFailingMetas = sortFailingChips(mappedFailingMetas, {
        knownOnly: m => m.link.knownOnly,
        time: m => getCommitTime(m.session),
        outcomeRank: m => outcomeRank(m.session.outcome),
        label: m => getChipLabel(m)
    });

    const failingChips = sortedFailingMetas.slice(0, MAX_FAILING_CHIPS);
    const failingOverflow = sortedFailingMetas.slice(MAX_FAILING_CHIPS);
    const failureColor = statusColors.get(StatusColor.Failure)!;

    // unspecified is worse than failed
    const worstColor = (items: { session: TestSessionResult }[]): string =>
        items.some(m => m.session.phasesUnspecifiedCount > 0) ? statusColors.get(StatusColor.Unspecified)! : failureColor;

    const describeFailure = (session: TestSessionResult): string => [
        session.phasesUnspecifiedCount > 0 ? catastrophicText(session.phasesUnspecifiedCount) : undefined,
        session.phasesFailedCount > 0 ? failuresText(session.phasesFailedCount) : undefined
    ].filter(s => !!s).join(", ");

    const describeChip = (m: { session: TestSessionResult, link: FailureLink }): { title: string, cueColor?: string } => ({
        title: describeFailure(m.session) + (m.link.newCount > 0 ? `\n${m.link.newCount} New` : ""),
        cueColor: m.link.target ? testIssueColor(m.link.target === 'new') : undefined
    });

    const overflowCue = (items: { link: FailureLink }[]): string | undefined =>
        items.some(m => m.link.target === 'new') ? testIssueColor(true) : items.some(m => m.link.target === 'known') ? testIssueColor(false) : undefined;

    const renderChip = (key: string, text: string, title: string, onClick?: () => void, href?: string, cueColor?: string, outcomeColor?: string): JSX.Element => {
        return <ChipTag key={key} text={text} cueColor={cueColor} outcomeColor={outcomeColor} title={title} onClick={onClick ? () => onClick() : undefined} href={href} />;
    }

    const maxDaysBehind = outOfSyncMetas.reduce((max, m) => Math.max(max, m.daysBehind), 0);
    const outOfSyncTitle = outOfSyncMetas.map(m => `${m.name}: ${m.session.commitId} (${m.daysBehind}d behind)`).join("\n") + `\nLatest: ${latestCommit.id}`;

    return <Stack style={{ cursor: "pointer", padding: "6px 8px", borderBottom: `1px solid ${dashboard.darktheme ? "#2f3336" : "#e0e0e0"}` }} onClick={() => expandCard(!expanded)}>
            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 12 }}>
                <Stack horizontal verticalAlign="center" style={{ width: 300 }}>
                    <Stack className="horde-no-darktheme" style={{ paddingTop: 1, paddingRight: 4 }}>
                        <FontIcon style={{ fontSize: 13 }} iconName={expanded ? "ChevronDown" : "ChevronRight"} />
                    </Stack>
                    <Text style={{ maxWidth: bFromToday ? 252 : 270, fontWeight: 600, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap' }} title={`${test.name} - ${commonMetaString}`}>{test.name}{maskMetaString && <span style={{ fontSize: 11 }}> - {maskMetaString}</span>}</Text>
                    {bFromToday && <FontIcon style={{ fontSize: 11, flexShrink: 0, marginLeft: 'auto', color: getTestSessionStatusColor(worstSession(todaySessions)!) }} iconName="FlameSolid" title="Results from today" />}
                </Stack>

                <Stack style={{ width: SUMMARY_BAR_WIDTH }}>
                    {StatusBar(testStack, SUMMARY_BAR_WIDTH, SUMMARY_BAR_HEIGHT, statusColors.get(StatusColor.Success)!, { margin: '3px !important' })}
                    <Stack horizontal style={{ marginLeft: '5px' }} tokens={{ childrenGap: 3 }}>
                        {!!testUnspecified && <Text variant="xSmall" style={{ color: statusColors.get(StatusColor.Unspecified), minWidth: `${testUnspecifiedFactor * 100}%` }} title={catastrophicText(testUnspecified)}> {testUnspecified}</Text>}
                        {!!testFailed && <Text variant="xSmall" style={{ color: failureColor, minWidth: `${testFailedFactor * 100}%` }} title={failuresText(testFailed)}> {testFailed}</Text>}
                    </Stack>
                </Stack>

                <Stack horizontal tokens={{ childrenGap: 4 }}>
                    <DefaultButton style={{ minWidth: 25, fontSize: 10, padding: 1, height: 20 }} title="Grid Phase view" onClick={(ev) => {
                        ev.stopPropagation();
                        handler.setSearchParam('grid', test.id);
                    }}><FontIcon style={{ fontSize: 15 }} iconName="TimelineMatrixView"/></DefaultButton>
                    <DefaultButton style={{ minWidth: 25, fontSize: 10, padding: 1, height: 20 }} title="History view" onClick={(ev) => {
                        ev.stopPropagation();
                        onHistoryClick(test, onDetailsClick);
                    }}><FontIcon style={{ fontSize: 15 }} iconName="Timeline"/></DefaultButton>
                </Stack>

                {(knownIssues.length > 0 || unacknowledgedFingerprints.length > 0) &&
                    <Stack style={{ width: 28 }}>
                        <Stack className={getHoverClass()} style={{ borderRadius: 4, overflow: 'hidden', cursor: 'pointer', userSelect: 'none' }}
                            onClick={(ev) => {
                                ev.stopPropagation();
                                // open the test issue tracker
                                handler.setSearchParam('issues', test.id);
                            }}
                            title={`Issues:\n${unacknowledgedFingerprints.length} New\n${knownIssues.length} Known`}>
                            <IssueHalf count={unacknowledgedFingerprints.length} color={testIssueColor(true)} />
                            <IssueHalf count={knownIssues.length} color={testIssueColor(false)} />
                        </Stack>
                    </Stack>
                }

                <Stack grow horizontal wrap verticalAlign="center" tokens={{ childrenGap: 4 }}>
                    {failingChips.map(m => { const { title, cueColor } = describeChip(m); return renderChip(`fail_${m.session.id}`, getChipLabel(m), title, () => onDetailsClick(m.session, m.link.phaseKey), getSessionHref(m.session, m.link.phaseKey), cueColor, worstColor([m])); })}
                    {failingOverflow.length > 0 &&
                        <OverflowChip text={`+${failingOverflow.length}`} cueColor={overflowCue(failingOverflow)} outcomeColor={worstColor(failingOverflow)}
                            items={failingOverflow.map(m => { const { title, cueColor } = describeChip(m); return { key: m.session.id, label: getChipLabel(m), detail: title, cueColor, outcomeColor: worstColor([m]), onClick: () => onDetailsClick(m.session, m.link.phaseKey), href: getSessionHref(m.session, m.link.phaseKey) }; })} />
                    }
                    {maxDaysBehind >= MIN_DAYS_BEHIND_CALLOUT &&
                        <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 3 }} title={outOfSyncTitle}>
                            <FontIcon style={{ fontSize: 11, color: outOfSyncColor }} iconName="Warning" />
                            <Text variant="xSmall" style={{ color: outOfSyncColor }}>{outOfSyncMetas.filter(m => m.daysBehind >= MIN_DAYS_BEHIND_CALLOUT).length} behind {latestCommit.id} - up to {maxDaysBehind}d</Text>
                        </Stack>
                    }
                </Stack>
            </Stack>
            {!!expanded &&
                <Stack style={{ paddingLeft: 20, paddingTop: 6 }} tokens={{ childrenGap: 4 }}>
                    {metaElements}
                </Stack>
            }
        </Stack>
});

// summary row for a test without results, with a grayed out dummy bar
const MissingTestRow: React.FC<{ test: TestNameRef }> = ({ test }) => {
    return <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 12 }} style={{ padding: "6px 8px", borderBottom: `1px solid ${dashboard.darktheme ? "#2f3336" : "#e0e0e0"}` }}>
            <Stack horizontal verticalAlign="center" style={{ width: 300, paddingLeft: 17 }}>
                <Text style={{ maxWidth: 270, fontWeight: 600, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap' }} title={`${test.name} - ${test.team}`}>{test.name}</Text>
            </Stack>
            <Stack style={{ width: SUMMARY_BAR_WIDTH }} title="No results">
                <Stack style={{ width: SUMMARY_BAR_WIDTH - 6, height: SUMMARY_BAR_HEIGHT, margin: 3, backgroundColor: dashboard.darktheme ? "#ffffff1f" : "#0000001f", opacity: 0.6 }} />
            </Stack>
        </Stack>
}

// the environments of a test that have a latest result, minus the ones the tag filter leaves out
export const latestResultsOf = (status: TestMetaStatus | undefined, metadata: Iterable<MetadataRef>, selectedTags: TestTagRef[] | undefined): [MetadataRef, TestSessionStatus][] => {
    const results: [MetadataRef, TestSessionStatus][] = [];
    for (const meta of metadata) {
        const metaStatus = status?.sessions.get(meta);
        if (!metaStatus?.getLastSession()) continue;
        // skip if it filters by tags and no tag match
        if (!!selectedTags && !metaStatus.includeTags(selectedTags)) continue;
        results.push([meta, metaStatus]);
    }
    return results;
}

const filterSessionsWithMetaMask = (testStatus: TestStatus, filteredTests: TestNameRef[], selectedTags: TestTagRef[] | undefined, handler: TestDataHandler): [[TestNameRef, [MetadataRef, TestSessionStatus][]][], [TestNameRef, [MetadataRef, TestSessionStatus][]][], SameNameMetaMask] => {
    const filteredMetadata = handler.filteredMetadata;

    const metaMask = new SameNameMetaMask();

    const failing: [TestNameRef, [MetadataRef, TestSessionStatus][]][] = [];
    const passing: [TestNameRef, [MetadataRef, TestSessionStatus][]][] = [];
    const testFailureCount: Map<TestNameRef, number> = new Map();

    filteredTests.forEach(test => {
        // sort by failed
        const status = testStatus!.tests.get(test)!;
        let totalFailureCount = 0;

        const metaRefs: MetadataRef[] = [];
        metaMask.add(test, metaRefs);

        const metaResults = latestResultsOf(status, filteredMetadata, selectedTags);

        metaResults.forEach(([meta, metaStatus]) => {
            const session = metaStatus.getLastSession()!;
            const outcome = session.outcome;
            if ( outcome === TestOutcome.Failure || outcome === TestOutcome.Unspecified ) {
                totalFailureCount += session.phasesFailedCount + session.phasesUnspecifiedCount;
            }

            metaRefs.push(meta);
        });

        if (totalFailureCount > 0) {
            failing.push([test, metaResults]);
            testFailureCount.set(test, totalFailureCount);
        } else {
            passing.push([test, metaResults]);
        }
    });

    failing.sort(([testA, ], [testB, ]) => testFailureCount.get(testB)! - testFailureCount.get(testA)!);

    return [failing, passing, metaMask];
}

export const TestSummary: React.FC<{ handler: TestDataHandler }> = ({ handler }) => {
    const [historyState, setHistoryState] = useState<{test?: TestNameRef, onClick?: SessionCallback}>({});
    const searchTestId = handler.getSearchParam('history');
    if (!searchTestId) {
        historyState.test = historyState.onClick = undefined;
    }
    
    const onDetailsClick = useCallback((session: TestSessionResult, phaseKey?: string) => {
        if (session.testDataId) {
            handler.setSearchParam('session', session.testDataId);
            // drop a stale phase from a previous view
            if (phaseKey) handler.setSearchParam('phase', phaseKey);
            else handler.removeSearchParam('phase');
        }
        else {
            const href = getSessionHref(session);
            if (href) window.open(href, '_blank');
        }
    }, []);

    // fetch known test issues for the tests that have error fingerprints, like the health view
    useEffect(() => {
        const status = handler.selectedStatusStream;
        if (!status) return;
        const tests = handler.filteredTests.filter(test => {
            const testSessions = status.tests.get(test)?.sessions;
            return handler.filteredMetadata.some(meta => !!testSessions?.get(meta)?.getLastSession()?.errorFingerprints?.size);
        });
        if (tests.length) {
            testIssueHandler.query(tests);
        }
    }, [handler.filterUpdated, handler.selectedStatusStream, handler.selectedStatusStream?.tests.size]);

    const testStatus = handler.selectedStatusStream;
    const filteredTests = handler.filteredTests;
    const missingTests = handler.filteredTestsWithoutResults;
    if (!filteredTests.length && !missingTests.length) {
        return null;
    }

    const selectedTags = handler.selectedTags;

    const [failingTestSessions, passingTestSessions, metaMask] = testStatus && filteredTests.length
        ? filterSessionsWithMetaMask(testStatus, filteredTests, selectedTags, handler)
        : [[], [], new SameNameMetaMask()] as ReturnType<typeof filterSessionsWithMetaMask>;

    const testSummaryTemplate =([test, sessions]) => {

        if (searchTestId && !historyState.test && test.id === searchTestId) {
            historyState.test = test;
            historyState.onClick = onDetailsClick;
        }

        return <TestSummaryRow key={`test_summary_${test.id}`}
                    test={test}
                    sessions={sessions.map(([meta, status]) => [meta, status.getLastSession()] as [MetadataRef, TestSessionResult])}
                    maskMetaString={metaMask.describe(test, sessions[0]?.[0])} handler={handler}
                    onHistoryClick={(test: TestNameRef, onClick: SessionCallback) => {
                        setHistoryState({test: test, onClick: onClick});
                        handler.setSearchParam('history', test.id);
                    }}
                    onDetailsClick={onDetailsClick}
                />

    }

    const failingTests = failingTestSessions.map(testSummaryTemplate);
    const passingTests = passingTestSessions.map(testSummaryTemplate);

    const { hordeClasses } = getHordeStyling();

    return <Stack>
            {!!historyState.test &&
                <TestHistoryModal
                    test={historyState.test}
                    handler={handler}
                    onDismiss={() => {
                        setHistoryState({});
                        handler.removeSearchParam('history');
                    }}
                    onDetailsClick={historyState.onClick!}
                />
            }
            <Stack tokens={{childrenGap: 12}}>
                {failingTests.length > 0 &&
                    <Stack className={hordeClasses.raised}>
                        <Stack style={{ paddingBottom: 12 }}>
                            <Stack>
                                <Text style={{ fontFamily: "Horde Open Sans Semibold" }} variant='medium'>Latest Failing Test Results</Text>
                            </Stack>
                        </Stack>
                        <Stack style={{ paddingLeft: 12 }} tokens={{ childrenGap: 4 }}>
                            <Stack style={{ width: "100%" }}>
                                {failingTests}
                            </Stack>
                        </Stack>
                    </Stack>
                }
                {passingTests.length > 0 &&
                    <Stack className={hordeClasses.raised}>
                        <Stack style={{ paddingBottom: 12 }}>
                            <Stack>
                                <Text style={{ fontFamily: "Horde Open Sans Semibold" }} variant='medium'>Latest Passing Test Results</Text>
                            </Stack>
                        </Stack>
                        <Stack style={{ paddingLeft: 12 }} tokens={{ childrenGap: 4 }}>
                            <Stack style={{ width: "100%" }}>
                                {passingTests}
                            </Stack>
                        </Stack>
                    </Stack>
                }
                {missingTests.length > 0 &&
                    <Stack className={hordeClasses.raised}>
                        <Stack style={{ paddingBottom: 12 }}>
                            <Stack>
                                <Text style={{ fontFamily: "Horde Open Sans Semibold" }} variant='medium'>Missing Test Results</Text>
                            </Stack>
                        </Stack>
                        <Stack style={{ paddingLeft: 12 }} tokens={{ childrenGap: 4 }}>
                            <Stack style={{ width: "100%" }}>
                                {missingTests.map(test => <MissingTestRow key={`test_missing_${test.id}`} test={test} />)}
                            </Stack>
                        </Stack>
                    </Stack>
                }
            </Stack>
        </Stack>
}