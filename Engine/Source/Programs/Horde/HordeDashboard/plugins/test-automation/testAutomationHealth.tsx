// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DetailsList, FontIcon, IColumn, IconButton, Label, Modal, SelectionMode, Stack, Text, HoverCard, HoverCardType, IPlainCardProps, DirectionalHint, DetailsListLayoutMode, Spinner, SpinnerSize, Toggle, DatePicker, ComboBox, IComboBoxOption, FocusZone, FocusZoneTabbableElements, FocusTrapCallout, PrimaryButton, DefaultButton, TooltipHost, TooltipOverflowMode, TooltipDelay, Link, IRenderFunction, IDetailsHeaderProps, Sticky, StickyPositionType, ScrollablePane, IContextualMenuProps, Pivot, PivotItem, IPivotItemProps, mergeStyles } from "@fluentui/react";
import { MetadataRef, TestDataHandler, TestMetaStatus, TestNameRef, TestSessionResult } from "./testData";
import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { observer } from "mobx-react-lite";
import { TestOutcome } from "./api";
import { EditableTextField, SameNameMetaMask, StreamSelector, tagColors, UserPickerModal, styles, getStatusColors, TestHealthDetailsType, testHealthDetailsIcons, TestNotificationState, testNotificationIcons, testNotificationLabels, testNotificationOrders, getTestNotificationState } from "./testAutomationCommon";
import { TestHistoryGraphWidget, getRestoredCompareStream } from "./testAutomationSummary";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { projectStore } from "horde/backend/ProjectStore";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { getShortNiceTime, msecToElapsed } from "horde/base/utilities/timeUtils";
import { aggregateMetaHealth, booleanColors, cadenceColors, cadenceOrders, computeCadence, computeHealth, healthColors, healthStars, minHealthWeight, TestCadence, TestHealth, TestHealthCounts, TestHealthExplain, TestHealthItem, TestHealthTiming, TestMetaHealth, usersInfoCache } from "./testHealthData";
import { GetUserResponse, DeepLinkResponse } from "horde/backend/Api";
import { errorDialogStore } from "horde/components/error/ErrorStore";
import backend from "horde/backend";
import { downloadCsv } from "horde/base/utilities/csvDownload";
import { TestIssuesSplitPanel } from "./testAutomationIssue";
import { testIssueColor } from "./testAutomationIssueList";
import { testIssueHandler } from "./testIssue";
import { testTeamHandler } from "./testTeam";
import { firstOwnerLabel } from "./testOwners";
import { getSessionHref } from "./testAutomationLinks";
import { TeamPicker, teamPickValue } from "./testAutomationTeam";
import { TeamHealthStrip } from "./testAutomationTeamStrips";
import { badgeStyle, harnessColors, healthBadgeBackground, ProfileBadge, profileColors, syncMetaColorDomains, TeamBadge, teamColorBorder, teamColors, teamLabel, userTagStyle } from "./testMetaBadges";

/// Colors
const textEmphasisColor = () => dashboard.darktheme? "#ffffff75" : "#00000075";
const badgeLightTextColor = () => dashboard.darktheme? "#ffffffe0" : "#ffffff";
const borderCardColor = () => dashboard.darktheme ? "#2D2B29" : "#EDEBE9";

// Makes the Pivot's outer container fill its parent so the tab content (e.g. the Issues DetailsList) can grow to the available height.
const pivotFillClass = mergeStyles({ display: 'flex', flexDirection: 'column', flexGrow: 1, minHeight: 0 });

const healthStyles = {
    userTag: userTagStyle,
    badge: badgeStyle
}

enum UserType {
    Owner = "Owner",
    Customers = "Customers",
}

const onRenderIntentCard = (item: TestHealthItem): JSX.Element => {
    return <Stack style={{pointerEvents: 'none', padding: 10, maxWidth: 300, border: `1px solid ${borderCardColor()}`}} tokens={{childrenGap: 5}}>{item.intent}</Stack>
}

// Blocks hover cards while the details dialog is open and briefly after
let hoverCardsBlocked = false;
let hoverCardsUnblockTimer: ReturnType<typeof setTimeout> | undefined;

const shouldBlockHoverCard = () => hoverCardsBlocked;

const renderTestTitle = (item: TestHealthItem): JSX.Element => {
    const maskMetaString = item.displayMeta;
    let title = item.name;
    if (maskMetaString) title += ` - ${maskMetaString}`;
    const DetailsCardProps: IPlainCardProps | undefined = item.intent? {
        onRenderPlainCard: onRenderIntentCard,
        renderData: item,
        directionalHint: DirectionalHint.topLeftEdge,
        calloutProps: { isBeakVisible: true }
    } : { onRenderPlainCard: () => null /** empty card */ };
    return <HoverCard shouldBlockHoverCard={shouldBlockHoverCard} plainCardProps={DetailsCardProps} type={HoverCardType.plain} cardOpenDelay={300} sticky={false} styles={{host: {width: '100%'}}}>
                <Text title={title} style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap'}}>
                    {item.name}{maskMetaString && <span style={{fontSize: 11}}> - {maskMetaString}</span>}
                </Text>
            </HoverCard>
}

const onRenderIssuesExplainCard = (item: TestHealthItem): JSX.Element => {
    return <Stack style={{pointerEvents: 'none', padding: 10}} tokens={{childrenGap: 5}}>
                {!!item.unacknowledgedIssues.length &&
                    <Stack style={{padding: '2px 5px', borderRadius: 5, fontWeight: 600, backgroundColor: testIssueColor(true)}} horizontal>
                        <Stack grow>New &nbsp;</Stack><Stack horizontalAlign="end">{item.unacknowledgedIssues.length}</Stack>
                    </Stack>
                }
                {!!item.knownIssues.length &&
                    <Stack style={{padding: '2px 5px', borderRadius: 5, fontWeight: 600, backgroundColor: testIssueColor(false)}} horizontal>
                        <Stack grow>Known &nbsp;</Stack><Stack horizontalAlign="end">{item.knownIssues.length}</Stack>
                    </Stack>
                }
            </Stack>
}

const renderIssuesBadge = (item: TestHealthItem, withCard: boolean = true): JSX.Element => {
    const newCount = item.unacknowledgedIssues.length;
    const knownCount = item.knownIssues.length;
    const StatusCardProps: IPlainCardProps | undefined = (newCount + knownCount) > 0? {
        onRenderPlainCard: onRenderIssuesExplainCard,
        renderData: item,
        directionalHint: DirectionalHint.rightCenter,
        calloutProps: { isBeakVisible: true }
    } : { onRenderPlainCard: () => null /** empty card */ };
    // one chip split vertically: new on top, known at the bottom
    const renderHalf = (count: number, color: string | undefined): JSX.Element =>
        <Stack horizontalAlign="center" verticalAlign="center" style={{ height: 12, backgroundColor: count > 0 ? color : healthBadgeBackground() }}>
            <Text style={{ fontSize: 10, lineHeight: 12, fontWeight: 600, color: count > 0 ? badgeLightTextColor() : undefined, opacity: count > 0 ? 1 : 0.5 }}>{count}</Text>
        </Stack>;
    const chip = <Stack style={{ borderRadius: 4, overflow: 'hidden', height: 24, width: '100%', cursor: 'inherit' }}>
                    {renderHalf(newCount, testIssueColor(true))}
                    {renderHalf(knownCount, testIssueColor(false))}
                </Stack>;
    // no hover card when nested in another interactive control
    if (!withCard) {
        return chip;
    }
    return <HoverCard shouldBlockHoverCard={shouldBlockHoverCard} plainCardProps={StatusCardProps} type={HoverCardType.plain} cardOpenDelay={20} sticky={false} styles={{host: {width: '100%'}}}>
                {chip}
            </HoverCard>
}

const maxProblematicMeta = 5;

// Metadata dragging the health down: worse than the overall health, or Unstable and below
const getProblematicMeta = (item: TestHealthItem): TestMetaHealth[] => {
    if (item.metaHealths.length < 2) return [];
    const overallStars = healthStars.get(item.health)!;
    const unstableStars = healthStars.get(TestHealth.Unstable)!;
    return item.metaHealths
        .filter(m => { if (m.weight < minHealthWeight) return false; const stars = healthStars.get(m.health)!; return stars > 0 && (stars < overallStars || stars <= unstableStars); })
        .sort((a, b) => healthStars.get(a.health)! - healthStars.get(b.health)! || b.explain.failureRate - a.explain.failureRate);
}

const onRenderProblematicMeta = (item: TestHealthItem): JSX.Element | null => {
    const problematic = getProblematicMeta(item);
    if (!problematic.length) return null;
    const commonKeys = MetadataRef.identifyCommonKeys(item.metaHealths.map(m => m.meta));
    return <Stack tokens={{childrenGap: 3}} style={{borderTop: "1px solid rgba(128, 128, 128, 0.5)", paddingTop: 8, marginTop: 3}}>
                <Text style={{fontWeight: 600}}>Environments</Text>
                <Stack style={{paddingLeft: 10, fontWeight: 600}}>Failure</Stack>
                {problematic.slice(0, maxProblematicMeta).map(m =>
                    <Stack key={m.meta.id} horizontal verticalAlign="center" style={{paddingLeft: 20, fontSize: 11}}>
                        <Stack grow>&bull; {m.meta.getValuesExcept(commonKeys).join(" / ") || m.meta.orderedValues.join(" / ")} &nbsp;</Stack>
                        <Stack horizontal horizontalAlign="end" verticalAlign="center" tokens={{childrenGap: 6}}>
                            <Stack horizontal>{new Array(healthStars.get(m.health)).fill(1).map((_, i) => <FontIcon key={`star-${i}`} style={{ fontSize: 9, color: healthColors.get(m.health) }} iconName="Star" />)}</Stack>
                            <span>{m.explain.failureRate}%</span>
                        </Stack>
                    </Stack>)}
                {problematic.length > maxProblematicMeta && <Text style={{paddingLeft: 20, fontSize: 11}}>+{problematic.length - maxProblematicMeta} more</Text>}
            </Stack>
}

const onRenderExplainCard = (item: TestHealthItem): JSX.Element => {
    const explainData: TestHealthExplain = item.healthExplain!;
    return <Stack style={{pointerEvents: 'none', padding: 10}} tokens={{childrenGap: 5}}>
                {!!item.underAudit && <Stack style={{ padding: 4, borderRadius: 4, backgroundColor: booleanColors.get(true) }}><Text>Under Audit</Text></Stack>}
                <Stack style={{ padding: 4, borderRadius: 4, backgroundColor: healthBadgeBackground()}}><Text style={{color: healthColors.get(item.health), fontWeight: 800}}>{item.health}</Text></Stack>
                {item.metaHealths.length > 1 && <Text style={{fontWeight: 600}}>Global</Text>}
                <Stack style={{paddingLeft: item.metaHealths.length > 1 ? 10 : 0}} tokens={{childrenGap: 5}}>
                    {!!explainData.successRate &&
                        <Stack horizontal>
                            <Stack grow style={{fontWeight: 600}}>Success &nbsp;</Stack><Stack horizontalAlign="end">{explainData.successRate}%</Stack>
                        </Stack>
                    }
                    {!!explainData.failureRate &&
                        <Stack>
                            <Stack horizontal><Stack grow style={{fontWeight: 600}}>Failure &nbsp;</Stack><Stack horizontalAlign="end">{explainData.failureRate}%</Stack></Stack>
                            {!!explainData.catastrophicFailureRate &&
                                <Stack style={{paddingLeft: 10, fontSize: 11}} horizontal>
                                    <Stack grow>&bull; Catastrophic &nbsp;</Stack><Stack horizontalAlign="end">{explainData.catastrophicFailureRate}%</Stack>
                                </Stack>
                            }
                            {!!explainData.redundantErrorRate &&
                                <Stack style={{paddingLeft: 10, fontSize: 11}} horizontal>
                                    <Stack grow>&bull; Redundant &nbsp;</Stack><Stack horizontalAlign="end">{explainData.redundantErrorRate}%</Stack>
                                </Stack>
                            }
                        </Stack>
                    }
                </Stack>
                {onRenderProblematicMeta(item)}
            </Stack>
}

const renderHealthBadge = (item: TestHealthItem, width?: number): JSX.Element => {
    const StatusCardProps: IPlainCardProps | undefined = item.healthExplain? {
        onRenderPlainCard: onRenderExplainCard,
        renderData: item,
        directionalHint: DirectionalHint.rightCenter,
        calloutProps: { isBeakVisible: true }
    } : { onRenderPlainCard: () => null /** empty card */ };
    return <HoverCard shouldBlockHoverCard={shouldBlockHoverCard} plainCardProps={StatusCardProps} type={HoverCardType.plain} cardOpenDelay={20} sticky={false}>
                <Stack style={{backgroundColor: item.underAudit? booleanColors.get(true) : healthBadgeBackground(), padding: 3, borderRadius: 4, width: width, height: 24, cursor: 'inherit'}} horizontal verticalAlign="center" tokens={{childrenGap: 3}} horizontalAlign="center">
                    {new Array(healthStars.get(item.health)).fill(1).map((_, i) => <FontIcon key={`star-${i}`} style={{ fontSize: 11, color: healthColors.get(item.health) }} iconName="Star" />)}
                </Stack>
            </HoverCard>
}

export const NotificationCell: React.FC<{ item: TestHealthItem }> = ({ item }) => {
    const state = getTestNotificationState(item);
    return <Stack style={{backgroundColor: booleanColors.get(state !== TestNotificationState.Set), padding: 3, borderRadius: 4, cursor: 'default'}} horizontalAlign="center" title={testNotificationLabels.get(state)}>
                <FontIcon iconName={testNotificationIcons.get(state)} style={{fontSize: 16, padding: 1}} />
            </Stack>
}

export const compareNotification = (a: TestHealthItem, b: TestHealthItem): number => {
    const order = (i: TestHealthItem) => testNotificationOrders.get(getTestNotificationState(i))!;
    return order(a) - order(b) || (a.notification ?? "").localeCompare(b.notification ?? "");
}

type TestHealthColumn = IColumn & {
    compare?: (a: TestHealthItem, b: TestHealthItem) => number;
}

type TestHealthListState = {
    items: TestHealthItem[];
    columns: TestHealthColumn[];
}

const getHealthColumns = (items: TestHealthItem[], columns: TestHealthColumn[], onClickItem: (item: TestHealthItem, subview?: TestHealthDetailsType) => void, setListState: (state: TestHealthListState) => void): TestHealthColumn[] => {
    const innerState: TestHealthListState = {
        items: items,
        columns: []
    }
    
    const onClickColumn = (column: TestHealthColumn) => {
        const newColumns: TestHealthColumn[] = innerState.columns.slice();
        const cColumn: TestHealthColumn = newColumns.find(c => column.key === c.key)!;
        newColumns.forEach(newColumn => {
            if (newColumn === cColumn) {
                newColumn.isSortedDescending = !newColumn.isSortedDescending;
                newColumn.isSorted = true;
            } else {
                newColumn.isSorted = false;
                newColumn.isSortedDescending = !newColumn.isSortedDescending;
            }
        });

        const newItems = items.slice().sort((a, b) => (cColumn.isSortedDescending? 1 : -1) * (cColumn.compare?.(a, b) ?? 0));

        setListState({
            items: newItems,
            columns: newColumns
        })
    }

    const newColumns: TestHealthColumn[] = [
        {
            key: 'name',
            name: 'Test',
            minWidth: 32,
            maxWidth: 250,
            isResizable: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                return <Stack onClick={() => onClickItem(item)} style={{cursor: 'pointer'}} horizontal>{renderTestTitle(item)}</Stack>
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => a.name.localeCompare(b.name)
        },
        {
            key: 'issues',
            name: 'Issues',
            minWidth: 38,
            maxWidth: 38,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                return <Stack onClick={() => onClickItem(item, TestHealthDetailsType.Issues)} style={{cursor: 'pointer', width: '100%'}} horizontal>{renderIssuesBadge(item)}</Stack>
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => (a.knownIssues.length + a.unacknowledgedIssues.length) - (b.knownIssues.length + b.unacknowledgedIssues.length)
        },
        {
            key: 'health',
            name: 'Health',
            minWidth: 80,
            maxWidth: 80,
            isResizable: true,
            isCollapsible: true,
            isSorted: true,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => <Stack onClick={() => onClickItem(item, TestHealthDetailsType.Trends)} style={{cursor: 'pointer'}}>{renderHealthBadge(item)}</Stack>,
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => healthStars.get(a.health)! - healthStars.get(b.health)!
        },
        {
            key: 'profile',
            name: 'Profile',
            minWidth: 90,
            maxWidth: 90,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                if (item.profile) return <ProfileBadge profile={item.profile} />;
                return <Stack style={healthStyles.badge} horizontalAlign="center" horizontal>
                            <Text title="N/A" style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap'}}>N/A</Text>
                        </Stack>
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => a.profile?.localeCompare(b.profile ?? "") ?? -1
        },
        {
            key: 'team',
            name: 'Team',
            minWidth: 90,
            maxWidth: 90,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                if (item.team) return <TeamBadge team={item.team} />;
                return <Stack style={{...healthStyles.badge, paddingLeft: 8, backgroundColor: healthBadgeBackground(), borderLeft: teamColorBorder()}} horizontalAlign="center" horizontal>
                            <Text title="N/A" style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap'}}>N/A</Text>
                        </Stack>
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => (teamLabel(a.team) ?? "").localeCompare(teamLabel(b.team) ?? "")
        },
        {
            key: 'owner',
            name: 'Owners',
            minWidth: 70,
            maxWidth: 120,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                return <OwnersCell item={item} />;
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => {
                const label = (i: TestHealthItem) => firstOwnerLabel(i.displayOwners, id => usersInfoCache.getInfo(id)?.name);
                return label(a).localeCompare(label(b));
            }
        },
        {
            key: 'hasNotification',
            name: 'Notification',
            minWidth: 32,
            maxWidth: 70,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => <NotificationCell item={item} />,
            onColumnClick: (_, column) => onClickColumn(column),
            compare: compareNotification
        },
        {
            key: 'tags',
            name: 'Tags',
            minWidth: 32,
            maxWidth: 300,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            onRender: (item: TestHealthItem) => {
                const content = <Stack horizontal verticalAlign="center" tokens={{childrenGap: 4}} wrap style={{maxWidth: 350}}>
                                    {item.nameRef?.tagRefs &&
                                        item.nameRef.tagRefs.keys().map(t => t.name).toArray().sort().map(tag =>
                                            <Stack key={`tag-${tag}`} style={{backgroundColor: tagColors.getTagColor(tag), borderRadius: 5, padding: '1px 4px', opacity: 0.8}}>
                                                <Text>#{tag}</Text>
                                            </Stack>
                                        )
                                    }
                                </Stack>;

                return <Stack style={{cursor: 'default', paddingTop: 2, height: 24, maskImage: 'linear-gradient(to right, white 70%, transparent)'}}>
                            <TooltipHost content={content} overflowMode={TooltipOverflowMode.Self}>{content}</TooltipHost>
                        </Stack>
            },
        },
        {
            key: 'cadence',
            name: 'Cadence',
            minWidth: 75,
            maxWidth: 120,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                return <Stack style={{...healthStyles.badge, backgroundColor: cadenceColors.get(item.cadence)}} horizontalAlign="center" horizontal>
                            <Text title={item.cadence} style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap'}}>{item.cadence}</Text>
                        </Stack>
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => cadenceOrders.get(a.cadence)! - cadenceOrders.get(b.cadence)!
        },
        {
            key: 'lastCompletedDate',
            name: 'Last Uninterrupted Run',
            minWidth: 75,
            maxWidth: 100,
            isResizable: true,
            isCollapsible: true,
            isSorted: false,
            isSortedDescending: true,
            onRender: (item: TestHealthItem) => {
                return <Text>{getShortNiceTime(item.timings?.latestCompletedRun, true, true)}</Text>
            },
            onColumnClick: (_, column) => onClickColumn(column),
            compare: (a: TestHealthItem, b: TestHealthItem) => (a.timings?.latestCompletedRun?.getTime() ?? 0) - (b.timings?.latestCompletedRun?.getTime() ?? 0)
        },
    ];
    
    newColumns.forEach(column => {
        innerState.columns.push(column);
        if (columns.length > 0) {
            // copy column states
            const oldColumn = columns.find(c => column.key === c.key);
            if (oldColumn) {
                column.isSorted = oldColumn.isSorted;
                column.isSortedDescending = oldColumn.isSortedDescending;
            }
        }
    });

    const sortedColumn = newColumns.find(item => item.isSorted);
    if (sortedColumn) {
        items.sort((a, b) => (sortedColumn.isSortedDescending? 1 : -1) * (sortedColumn.compare?.(a, b) ?? 0))
    }

    return innerState.columns;
}

const getTestHealthItems = (handler: TestDataHandler, stream?: string, test?: TestNameRef) => {
    if (!stream) {
        return [];
    }

    const testStatus = handler.getStatusStream(stream);
    if (!testStatus?.tests.size) {
        return [];
    }

    let filteredTests = handler.filteredTests;
    if (!filteredTests.length) {
        return [];
    }
    if (!!test) {
        if (!filteredTests.find(t => t === test)) {
            return [];
        }
        filteredTests = [test];
    }

    const filteredMetadata = handler.filteredMetadata;
    
    // collect data and reorganize it for computation
    const testHealths: TestHealthItem[] = [];
    const metaMask = new SameNameMetaMask();

    filteredTests.forEach((test) => {
        const status = testStatus!.tests.get(test);
        if (!status) return;

        let totalPhaseCount = 0;
        let totalUndefinedCount = 0;
        let totalFailureCount = 0;
        let totalSuccessCount = 0;
        let latestCompletedRun: Date | undefined;
        const testCompleteRunDurations: number[] = [];
        const testCatastrophicDurations: number[] = [];
        const errorFingerprints: Set<string> = new Set<string>();
        const latestErrorFingerprints: Set<string> = new Set<string>();
        const recipeIds: Set<string> = new Set<string>();

        const metaRefs: MetadataRef[] = [];
        const metaHealths: TestMetaHealth[] = [];
        metaMask.add(test, metaRefs);

        filteredMetadata.forEach(meta => {
            const metaStatus = status.sessions.get(meta);
            if (!metaStatus) return;

            const session = metaStatus.getLastSession();
            if (!session) return;

            if (session.recipeId) recipeIds.add(session.recipeId);

            // Latest aggregate: fingerprints from this metadata's most recent session only.
            session.errorFingerprints?.keys().forEach(fp => latestErrorFingerprints.add(fp));

            const metaCounts: TestHealthCounts = { phaseCount: 0, failureCount: 0, undefinedCount: 0, successCount: 0, fingerprintCount: 0 };
            const metaFingerprints: Set<string> = new Set<string>();

            metaStatus.history.forEach(session => {
                const outcome = session.outcome;
                if ( outcome === TestOutcome.Skipped ) return;

                switch (outcome) {
                    case TestOutcome.Unspecified:
                        testCatastrophicDurations.push(session.duration);
                        break;
                    case TestOutcome.Failure:
                    case TestOutcome.Success:
                        testCompleteRunDurations.push(session.duration);
                        if (!latestCompletedRun || session.start > latestCompletedRun) {
                            latestCompletedRun = session.start;
                        }
                        break;
                    default:
                }

                totalPhaseCount += session.phasesSucceededCount + session.phasesUnspecifiedCount + session.phasesFailedCount;
                totalFailureCount += session.phasesUnspecifiedCount + session.phasesFailedCount;
                totalUndefinedCount += session.phasesUnspecifiedCount;
                totalSuccessCount += session.phasesSucceededCount;
                session.errorFingerprints?.keys().forEach(error => errorFingerprints.add(error));

                metaCounts.phaseCount += session.phasesSucceededCount + session.phasesUnspecifiedCount + session.phasesFailedCount;
                metaCounts.failureCount += session.phasesUnspecifiedCount + session.phasesFailedCount;
                metaCounts.undefinedCount += session.phasesUnspecifiedCount;
                metaCounts.successCount += session.phasesSucceededCount;
                session.errorFingerprints?.keys().forEach(error => metaFingerprints.add(error));
            })

            metaCounts.fingerprintCount = metaFingerprints.size;
            const metaHealth = computeHealth(metaCounts);
            if (metaHealth) {
                metaHealths.push({ meta, health: metaHealth.health, explain: metaHealth.explain, weight: metaCounts.phaseCount });
            }

            metaRefs.push(meta);
        });

        // Compute Cadence
        let cadenceValue = TestCadence.NA;
        if (!!handler.filterState.weeks) {
            const bestMeta = metaRefs.reduce((pmeta, meta) => {
                const pCount = !!pmeta? status.sessions.get(pmeta)?.history.length ?? 0 : 0;
                const cCount = status.sessions.get(meta)?.history.length ?? 0;
                return cCount >= pCount ? meta : pmeta;
            }, undefined);
            const dedupedHistory = status.sessions.get(bestMeta!)?.history.filter((s, i, history) => history.findIndex(h => h.commitId === s.commitId) === i) ?? [];
            cadenceValue = computeCadence(dedupedHistory);
        }

        // Compute Health Heuristic
        let healthValue = TestHealth.NA;
        let healthExplain: TestHealthExplain | undefined;
        const pooled = computeHealth({ phaseCount: totalPhaseCount, failureCount: totalFailureCount, undefinedCount: totalUndefinedCount, successCount: totalSuccessCount, fingerprintCount: errorFingerprints.size });
        if (pooled) {
            healthValue = aggregateMetaHealth(metaHealths) ?? pooled.health;
            healthExplain = pooled.explain;
        }

        // Compute timings
        testCatastrophicDurations.sort();
        testCompleteRunDurations.sort();
        const midIndex1 = Math.floor(testCatastrophicDurations.length / 2);
        const midIndex2 = Math.floor(testCompleteRunDurations.length / 2);
        const timings: TestHealthTiming = {
            medianToInterruptSecs: testCatastrophicDurations.length === 0?
                            0 : testCatastrophicDurations.length % 2?
                                testCatastrophicDurations[midIndex1] : (testCatastrophicDurations[midIndex1] + testCatastrophicDurations[midIndex1 - 1]) / 2,
            medianToCompleteRunSecs: testCompleteRunDurations.length === 0?
                            0 : testCompleteRunDurations.length % 2?
                                testCompleteRunDurations[midIndex2] : (testCompleteRunDurations[midIndex2] + testCompleteRunDurations[midIndex2 - 1]) / 2,
            latestCompletedRun: latestCompletedRun,
        }

        const testHealthItem = new TestHealthItem(test, handler, stream);
        testHealthItem.metaRefs = metaRefs;
        testHealthItem.health = healthValue;
        testHealthItem.healthExplain = healthExplain;
        testHealthItem.metaHealths = metaHealths;
        testHealthItem.cadence = cadenceValue;
        testHealthItem.setLazyDisplayMeta(() => metaMask.describe(test, status.sessions.keys().find((meta) => !!meta)));
        testHealthItem.timings = timings;
        testHealthItem.errorFingerprints = latestErrorFingerprints;
        testHealthItem.linkRecipeIds(recipeIds);
        testIssueHandler.indexUpdated && testHealthItem.updateIssues();

        testHealths.push(testHealthItem);
    });

    return testHealths;
}

const TestHealthTimes: React.FC<{ test: TestHealthItem }> = ({test}) => {
    const [init, setInit] = useState<boolean>(false);

    useEffect(() => {
        test.fetchRecipes().then(() => setInit(true));
    }, [test]);

    if (!test.timings) return null;

    const medianToCompleteRunString = useMemo(() => test.timings? msecToElapsed(test.timings.medianToCompleteRunSecs * 1000, true, true) : "", [test]);
    const medianToInterruptString = useMemo(() => test.timings? msecToElapsed(test.timings.medianToInterruptSecs * 1000, true, true) : "", [test]);
    const timeoutString = useMemo(() => test.recipes? msecToElapsed(test.recipes.map(r => r.timeoutMinutes).reduce((acc, value) => value > acc? value : acc, 0 ) * 60 * 1000, true, true) : "", [test, init]);
    const colors = getStatusColors();

    return <Stack horizontal tokens={{childrenGap: 15}} style={{cursor: 'default'}}>
                <TooltipHost content="Median time to Complete a run" delay={TooltipDelay.zero}>
                    <FontIcon iconName="Completed" style={{fontSize: 14, paddingRight: 5, color: colors.get(StatusColor.Success)}}/>
                    {!!test.timings.medianToCompleteRunSecs && <span style={{color: textEmphasisColor()}}>{medianToCompleteRunString}</span>}
                    {!test.timings.medianToCompleteRunSecs && <span style={{color: textEmphasisColor()}}>n/a</span> }
                </TooltipHost>
                {!!test.timings.medianToInterruptSecs &&
                    <TooltipHost content="Median time to Interrupted run" delay={TooltipDelay.zero}>
                        <FontIcon iconName="ErrorBadge" style={{fontSize: 14, paddingRight: 5, color: colors.get(StatusColor.Unspecified)}} />
                        <span style={{color: textEmphasisColor()}}>{medianToInterruptString}</span>
                    </TooltipHost>
                }
                {!!test.recipes &&
                    <TooltipHost content="Max timeout" delay={TooltipDelay.zero}>
                        <FontIcon iconName="Recent" style={{fontSize: 14, paddingRight: 5, color: colors.get(StatusColor.Waiting)}} />
                        <span  style={{color: textEmphasisColor()}}>{timeoutString}</span>
                    </TooltipHost>
                }
            </Stack> 
}


type DeepLinkState = {
    directMessage: {
        isFetching?: boolean;
        url?: string;
    };
    notification: {
        channel?: string;
        isFetching?: boolean;
        url?: string;
    };
}

const ToolsMenu: React.FC<{items: TestHealthItem[]}> = ({items}) => {

    const options: IContextualMenuProps = {
        items: [
            {
                key: 'download',
                text: 'Download as CSV',
                iconProps: {iconName: 'Download'},
                onClick: () => {
                    downloadCsv(
                        items.map(item => item.getAsArray(usersInfoCache)),
                        'test-health.csv',
                        TestHealthItem.getFields()
                    );
                }
            },
        ],
    }

    return  <IconButton
                iconProps={{iconName: "ColumnOptions"}}
                menuProps={options}
                style={{
                    fontSize:16, height: 28,
                    border: '1px solid', borderColor: dashboard.darktheme ? "#4D4C4B" : "#6D6C6B", borderRadius: 4,
                    backgroundColor: dashboard.darktheme ? "rgba(255, 255, 255, 0.1)" : "",
                    color: dashboard.darktheme ? 'white' : 'grey'
                }}
            />
}

const OwnersCell: React.FC<{ item: TestHealthItem }> = observer(({ item }) => {
    testTeamHandler.subscribeToIndexUpdate();
    usersInfoCache.subscribeUpdate();
    item.subscribeUpdate();
    const owners = item.displayOwners ?? [];
    const inherited = item.ownersInherited;
    const firstName = usersInfoCache.getInfo(owners[0])?.name;
    const allNames = owners.map(o => usersInfoCache.getInfo(o)?.name ?? o).join(", ");
    return <Stack style={{...healthStyles.userTag, backgroundColor: booleanColors.get(owners.length === 0), cursor: 'default', height: '100%'}} horizontalAlign="center" verticalAlign="center" horizontal>
                {inherited && <FontIcon iconName="Family" style={{fontSize: 13, paddingRight: 4}} />}
                <Text title={inherited ? `Team owners: ${allNames}` : allNames} style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap'}}>
                    {owners.length > 0 && (firstName ?? <Spinner size={SpinnerSize.small}/>)}
                    {owners.length > 1 && ` +${owners.length - 1}`}
                    {owners.length === 0 && "N/A"}
                </Text>
            </Stack>;
});

export const MUTED_NOTIFICATION_NOTE = "The workflow is kept and resumes when the stream is unmuted.";

export const MuteNotificationControl: React.FC<{ test: TestHealthItem, stream: string, onUpdateItem: (item: TestHealthItem) => void }> = observer(({ test, stream, onUpdateItem }) => {
    test.subscribeUpdate();
    const muted = test.isNotificationMutedIn(stream);
    const disabled = !test.getNotification(stream) && !muted;
    // the dark theme forces the thumb colour, disabled or not
    const thumbStyle = disabled ? {'.ms-Toggle-thumb': {background: `${textEmphasisColor()} !important`}} : undefined;
    return <Stack horizontal verticalAlign="center" tokens={{childrenGap: 4}} style={{cursor: 'default', padding: '4px 12px', backgroundColor: booleanColors.get(muted)}} title={muted ? MUTED_NOTIFICATION_NOTE : undefined}>
                <Toggle label="Mute notifications" inlineLabel styles={{root: {marginBottom: 0, selectors: thumbStyle}}} checked={muted} disabled={disabled} onChange={(_, checked) => { test.setNotificationMuted(stream, !!checked); onUpdateItem(test); }} />
                {muted && <FontIcon iconName="Warning" aria-label={MUTED_NOTIFICATION_NOTE} style={{fontSize: 14, color: getStatusColors().get(StatusColor.Warnings)}} />}
            </Stack>
});

export const TestHealthView: React.FC<{ test: TestHealthItem, handler: TestDataHandler, onUpdateItem: (item: TestHealthItem) => void }> = observer(({ test, handler, onUpdateItem }) => {
    testTeamHandler.subscribeToIndexUpdate();
    const [streams, setStreams] = useState<{current: string, toCompare?: string}>(
        {
            current: handler.stream!,
            toCompare: getRestoredCompareStream(handler, test.nameRef, handler.stream!)
        });
    const [testHealthToCompare, setTestHealthToCompare] = useState<TestHealthItem | undefined>(getTestHealthItems(handler, streams.toCompare, test.nameRef).at(0));
    const [userPicker, setUserPicker] = useState<{target?: UserType, defaultUser?: GetUserResponse}>({});
    const [deepLinkState, setDeepLinkState] = useState<DeepLinkState>({directMessage: {}, notification: {}});
    const [, setUsersTick] = useState(0);

    const view = (handler.getSearchParam("subview") as string | undefined) ?? TestHealthDetailsType.Trends;

    const [notificationStream, setNotificationStream] = useState<string>(test.stream);
    useEffect(() => setNotificationStream(test.stream), [test.nameRef.id, test.stream]);
    const notification = test.getNotification(notificationStream);

    // reset deep link notification state when notification changes
    useEffect(() => {
        setDeepLinkState(prev => ({...prev, notification: {}}));
    }, [notification]);

    // fetch users info when test changes
    useEffect(() => {
        let userIds: string[] = [];
        if (test.user) {
            userIds.push(test.user);
        }
        if (test.displayOwners) {
            userIds = userIds.concat(test.displayOwners);
        }
        if (test.customers) {
            userIds = userIds.concat(test.customers);
        }
        if (userIds.length > 0) {
            // a list refresh may have replaced the item
            usersInfoCache.fetchUsersInfo(userIds).then((fetchedUsers) => { if (fetchedUsers.length > 0) { setUsersTick(t => t + 1); if (fetchedUsers.some(u => !!u && !!test.displayOwners?.includes(u.id))) onUpdateItem(test); } });
        }
        // reset deep link direct message state when users info changes
        setDeepLinkState(prev => ({...prev, directMessage: {}}));
    }, [test.user, test.displayOwners, test.customers]);

    // this view is always scoped to one test, backfill its full history for the current stream
    // in case query()'s capped whole-stream pass truncated it
    useEffect(() => {
        handler.queryTestSessions(test.nameRef, streams.current, true).catch((reason) => console.error(reason));
    }, [test, streams.current]);

    // load the compare stream restored from user storage
    useEffect(() => {
        if (!!streams.toCompare && streams.toCompare !== streams.current) {
            const toCompare = streams.toCompare;
            handler.queryTestSessions(test.nameRef, toCompare, true)
                .catch((reason) => console.error(reason))
                .finally(() => setTestHealthToCompare(getTestHealthItems(handler, toCompare, test.nameRef).at(0)));
        }
    }, [test]);

    handler.subscribeToAuditsLoading();
    handler.subscribeToRecipesLoading();
    test.subscribeUpdate();

    // collecting metadata
    const testStatus = handler.getStatusStream(streams.current)!.tests.get(test.nameRef) ?? new TestMetaStatus(test.nameRef);
    const hasResults = testStatus.sessions.size > 0;
    const compareHasResults = !!handler.getStatusStream(streams.toCompare!)?.tests.get(test.nameRef)?.sessions.size;
    let metadataSet = new Set(testStatus.getMetadata());
    if (!!streams.toCompare) {
        const toCompareMetadataList = handler.getStatusStream(streams.toCompare!)?.tests.get(test.nameRef)?.getMetadata();
        if (!!toCompareMetadataList) {
            metadataSet = metadataSet.union(new Set(toCompareMetadataList!));
        }
    }

    const commonMetaKeys = metadataSet.size === 1? handler.filterState.metadata?.keys().toArray() : MetadataRef.identifyCommonKeys(Array.from(metadataSet));
    const streamsWithTest = handler.getStreamsWithTest(test.nameRef);
    const availableStreams = streamsWithTest.filter((s) => s !== streams.current);

    const onClickStream = useCallback((targetStream: string) => {
        setStreams(prev => ({...prev, toCompare: undefined}));
        handler.queryTestSessions(test.nameRef, targetStream, true)
            .catch((reason) => console.error(reason))
            .finally(() => {
                setTestHealthToCompare(getTestHealthItems(handler, targetStream, test.nameRef).at(0));
                setStreams(prev => ({...prev, toCompare: targetStream}));
                userStorage.setItem(StoreKey.HistoryToCompare, targetStream);
            });
    }, [test]);

    const onDetailsClick = useCallback((session: TestSessionResult) => {
        if (session.testDataId) {
            handler.setSearchParam('session', session.testDataId);
        }
        else {
            const href = getSessionHref(session);
            if (href) window.open(href, '_blank');
        }
    }, []);

    const profileOptions: IComboBoxOption[] = profileColors.getDomain().map(p => ({key: p.toLowerCase(), text: p, styles: {optionText: {backgroundColor: profileColors.get(p), padding: 3, borderRadius: 4, minWidth: 72}}}));
    const harnessOptions: IComboBoxOption[] = harnessColors.getDomain().map(p => ({key: p.toLowerCase(), text: p}));
    const notificationOptions: IComboBoxOption[] | undefined = projectStore.streamById(notificationStream)?.workflows?.filter(w => !!w.reportChannel).map(w => ({key: w.id, text: w.id, data: w.id}));
    if (!!notificationOptions) {
        notificationOptions.unshift({key: 'disable', text: 'none', data: undefined});
    }
    const notificationReportChannel = projectStore.streamById(notificationStream)?.workflows?.find(w => w.id === notification)?.reportChannel;
    // a workflow without a report channel delivers nothing
    const notificationIcon = testNotificationIcons.get(getTestNotificationState({ notification: notificationReportChannel && notification, isNotificationMuted: test.isNotificationMutedIn(notificationStream) }));
    const notificationStreams = Array.from(new Set([test.stream, ...streamsWithTest, ...test.notificationStreams]));
    const getNotificationReportLinkAsync = useCallback(async () => {
        if (!!notificationReportChannel) {
            // a fetch still running when the stream changes resolves for the previous channel
            if (!!deepLinkState.notification.url && deepLinkState.notification.channel === notificationReportChannel) {
                return deepLinkState.notification.url;
            }
            setDeepLinkState(prev => ({...prev, notification: {isFetching: true}}));
            let response: DeepLinkResponse | undefined;
            try {
                response = await backend.getDeepLinkChannelLink(notificationReportChannel);
            } catch (error) { /* ignore */ } finally {
                setDeepLinkState(prev => ({...prev, notification: {isFetching: false, url: response?.url, channel: notificationReportChannel}}));
                if (!!response?.url) {
                    return response.url;
                } else {
                    errorDialogStore.set({
                        title: `Error Getting Report Channel Link ${notificationReportChannel}`,
                        message: "Failed to get a deep link to the report channel."
                    }, true);
                }
            }
        }
    }, [notificationReportChannel, deepLinkState.notification.url, deepLinkState.notification.channel]);
    const getDirectMessageLinkAsync = useCallback(async () => {
        if (!!test.displayOwners || !!test.customers) {
            if (!!deepLinkState.directMessage.url) {
                return deepLinkState.directMessage.url;
            }
            const userIds = [...(test.displayOwners ?? []), ...(test.customers ?? [])].filter(id => !!id) as string[];
            setDeepLinkState(prev => ({...prev, directMessage: {isFetching: true}}));
            let response: DeepLinkResponse | undefined;
            try {
                response = await backend.getDeepLinkDirectMessageLink(userIds);
            } catch (error) { /* ignore */ } finally {
                setDeepLinkState(prev => ({...prev, directMessage: {isFetching: false, url: response?.url}}));
                if (!!response?.url) {
                    return response.url;
                } else {
                    errorDialogStore.set({
                        title: "Error Getting Direct Message Link",
                        message: "Failed to get a deep link to the direct message channel with the users."
                    }, true);
                }
            }
        }
    }, [test.displayOwners, test.customers, deepLinkState.directMessage.url]);

    const tags = useMemo(() => test.nameRef?.tagRefs?.keys().map(t => t.name).toArray().sort(), [test]);

    const totalIssues = useMemo(() => test.knownIssues.length + test.unacknowledgedIssues.length, [test, test.updated]);
    const issuesTextHeader = totalIssues? 'Latest Issues' : 'No Issue';
    const renderTabLinkContent = (props?: IPivotItemProps, withBadge?: boolean): JSX.Element => {
        return <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 6 }} style={{ height: 30, paddingBottom: 6, boxSizing: 'border-box' }}>
            {!!props?.itemIcon && <FontIcon iconName={props.itemIcon as string} />}
            <Text>{props?.headerText}</Text>
            {withBadge && totalIssues > 0 && <Stack style={{ width: 28 }}>{renderIssuesBadge(test, false)}</Stack>}
        </Stack>;
    };
    const renderTabLink = (props?: IPivotItemProps) => renderTabLinkContent(props);
    const renderIssuesTabLink = (props?: IPivotItemProps) => renderTabLinkContent(props, true);

    return <Stack style={{height: '100%', minHeight: 0}}>
                {userPicker.target &&
                    <UserPickerModal
                        defaultUser={userPicker.defaultUser}
                        onSelect={(userId?: string) => {
                            switch(userPicker.target) {
                                case UserType.Owner :
                                    if (userId) {
                                        const owners = new Set(test.owners ?? []);
                                        owners.add(userId);
                                        test.owners = owners.keys().toArray();
                                        onUpdateItem(test);
                                    }
                                    break;
                                case UserType.Customers :
                                    if (userId) {
                                        const customers = new Set(test.customers ?? []);
                                        customers.add(userId);
                                        test.customers = customers.keys().toArray();
                                    }
                                    break;
                            }
                        }}
                        onClose={() => setUserPicker({})}
                    />
                }
                <Pivot
                    className={pivotFillClass}
                    selectedKey={view}
                    onLinkClick={(item) => {handler.setSearchParam("subview", item?.props?.itemKey ?? TestHealthDetailsType.Trends)}}
                    styles={{
                            root: { textAlign: 'center' },
                            itemContainer: { flexGrow: 1, minHeight: 0, display: 'flex', flexDirection: 'column', overflow: 'auto' },
                            link: { height: 26, lineHeight: 26 }, linkIsSelected: { height: 26, lineHeight: 26 }
                        }}
                    >
                    <PivotItem headerText="Info & Trends" itemKey={TestHealthDetailsType.Trends} itemIcon={testHealthDetailsIcons.get(TestHealthDetailsType.Trends)} onRenderItemLink={renderTabLink}>

                <Stack style={{position: 'relative', height: '100%', minHeight: 0}} horizontalAlign="center">
                    <Stack tokens={{childrenGap: 16}} style={{padding: '14px 14px 0px 14px', maxWidth: 1042}}>
                        <Stack horizontal tokens={{childrenGap: 12}}>
                            <Stack tokens={{childrenGap: 12}} grow>

                                <Stack horizontal tokens={{childrenGap: 12}} style={{paddingLeft: 8, backgroundColor: booleanColors.get(false)}}>
                                    <EditableTextField
                                        key={`intent-${test.updated}`}
                                        label="Intent"
                                        text={test.intent}
                                        onChange={(value) => test.intent = value}
                                        placeholder="a short description"
                                        loaded={handler.queryAuditsLoading}
                                    />
                                </Stack>

                                <Stack horizontal tokens={{childrenGap: 8}}>
                                    <ComboBox
                                        key={`profile-${test.updated}`}
                                        styles={{input: {backgroundColor: profileColors.get(test.profile)}, root: {backgroundColor: profileColors.get(test.profile), width: 170, height: 24}}}
                                        placeholder="Profile"
                                        allowFreeform
                                        autoComplete="off"
                                        options={profileOptions}
                                        text={test.profile}
                                        onChange={(_1, _2, _3, value) => { const lowerValue = value?.toLowerCase(); test.profile = profileOptions.find(o => o.key === lowerValue)?.text ?? value; onUpdateItem(test); }}
                                    />
                                    <TeamPicker
                                        key={`team-${test.updated}`}
                                        value={test.team}
                                        looseValues={teamColors.getDomain()}
                                        looseColor={(text) => teamColors.get(text)}
                                        onChange={(pick) => { test.team = teamPickValue(pick); onUpdateItem(test); }}
                                    />
                                    <ComboBox
                                        key={`harness-${test.updated}`}
                                        styles={{root: {width: 170, height: 24}}}
                                        placeholder="Harness"
                                        allowFreeform
                                        autoComplete="off"
                                        options={harnessOptions}
                                        text={test.harness}
                                        onChange={(_1, _2, _3, value) => { const lowerValue = value?.toLowerCase(); test.harness = harnessOptions.find(o => o.key === lowerValue)?.text ?? value; }}
                                    />
                                </Stack>

                                {tags &&
                                    <Stack horizontal verticalAlign="start" wrap grow style={{paddingLeft: 8, maxHeight: 160, overflowY: 'auto', overflowX: 'hidden'}}>
                                        {tags.map(tag =>
                                                <Stack key={`tag-${tag}`} style={{backgroundColor: tagColors.getTagColor(tag), borderRadius: 5, padding: '1px 4px', margin: '0px 2px 2px 0px', opacity: 0.8}}>
                                                    <Text>#{tag}</Text>
                                                </Stack>
                                            )
                                        }
                                    </Stack>
                                }

                            </Stack>
                            <Stack tokens={{childrenGap: 8}} grow>

                                <Stack horizontal verticalAlign="start" tokens={{childrenGap: 12}}>
                                    <Stack tokens={{childrenGap: 6}} style={{borderRadius: 4}} verticalAlign="start">
                                        <Label>Owners: </Label>
                                        <Stack horizontal tokens={{childrenGap: 6}} wrap>
                                            {test.displayOwners?.map((user, index) =>
                                                <Stack key={`o-${user}`} style={healthStyles.userTag} horizontal verticalAlign="center">
                                                    {test.ownersInherited && <FontIcon iconName="Family" style={{fontSize: 13, paddingRight: 6}} title="team owner" />}
                                                    <Text style={{color:textEmphasisColor(), whiteSpace: 'nowrap'}} title={index === 0 ? "primary owner" : undefined}>
                                                        {usersInfoCache.getInfo(user)?.name ?? <Spinner size={SpinnerSize.xSmall} />}
                                                    </Text>
                                                    {!test.ownersInherited && <FontIcon iconName="Cancel" style={{cursor: 'pointer', fontSize: 11, paddingLeft: 6}} title="remove" onClick={() => {test.owners = test.owners?.filter(o => o !== user); onUpdateItem(test);}}/>}
                                                </Stack>
                                            )}
                                            <Stack style={{...healthStyles.userTag, width: 46}} horizontal verticalAlign="center" horizontalAlign="center">
                                                {test.ownersInherited
                                                    ? <FontIcon iconName="PencilReply" style={{cursor: 'pointer', fontSize: 15, padding: 2}} title="override the team owners: copy them to this test, then edit them"
                                                        onClick={() => {test.owners = [...(test.teamOwners ?? [])]; onUpdateItem(test);}}
                                                    />
                                                    : <FontIcon iconName="AddTo" style={{cursor: 'pointer', fontSize: 15, padding: 2}} title="add an owner"
                                                        onClick={() => setUserPicker({target: UserType.Owner})}
                                                    />}
                                            </Stack>
                                        </Stack>
                                    </Stack>
                                    <Stack tokens={{childrenGap: 6}} style={{borderRadius: 4}} verticalAlign="start" grow>
                                        <Label>Customers: </Label>
                                        <Stack horizontal tokens={{childrenGap: 6}} wrap>
                                            {!!test.customers &&
                                                test.customers.map(user => {
                                                    return <Stack key={`c-${user}`} style={healthStyles.userTag} verticalAlign="center" horizontal>
                                                                <Text style={{color:textEmphasisColor(), whiteSpace: 'nowrap'}}>{usersInfoCache.getInfo(user)?.name ?? <Spinner size={SpinnerSize.xSmall} />}</Text>
                                                                <FontIcon iconName="Cancel" style={{cursor: 'pointer', fontSize: 11, paddingLeft: 6}} title="remove" onClick={() => {test.customers = test.customers?.filter(c => c !== user)}}/>
                                                            </Stack>
                                                })
                                            }
                                            <Stack style={{...healthStyles.userTag, width: 46}} verticalAlign="center" horizontalAlign="center">
                                                <FontIcon iconName="AddTo" style={{cursor: 'pointer', fontSize: 15, padding: 2}} title="add a customer"
                                                    onClick={() => setUserPicker({target: UserType.Customers})}
                                                />
                                            </Stack>
                                        </Stack>
                                    </Stack>
                                    {(!!test.displayOwners || !!test.customers) &&
                                        <Link onClick={() => { getDirectMessageLinkAsync().then(link => link && window.open(link, '_blank')); }} title="start chat with owners and customers" disabled={deepLinkState.directMessage.isFetching}>
                                            {!deepLinkState.directMessage.isFetching && <FontIcon iconName="OfficeChatSolid" style={{cursor: 'pointer', fontSize: 17, padding: 2}}/>}
                                            {!!deepLinkState.directMessage.isFetching && <Spinner style={{width: 24}} size={SpinnerSize.small} />}
                                        </Link>
                                    }
                                </Stack>

                                <Stack tokens={{childrenGap: 6}}>
                                    <Stack horizontal verticalAlign="center" tokens={{childrenGap: 6}}>
                                        <Label>Notifications in</Label>
                                        <StreamSelector streams={notificationStreams} selected={notificationStream} onClick={setNotificationStream} edited={test.editedNotificationStreams} />
                                    </Stack>
                                    <Stack tokens={{childrenGap: 6}} style={{paddingLeft: 12}}>
                                        <Stack horizontal verticalAlign="start" tokens={{childrenGap: 6}} style={{cursor: 'default'}}>
                                            <Label style={{whiteSpace: 'nowrap'}}>Degradation: </Label>
                                            {!notificationOptions && <Text style={{color:textEmphasisColor(), cursor: 'default'}}>no workflow available in this stream</Text>}
                                            {!!notificationOptions &&
                                                <Stack horizontalAlign="end" horizontal>
                                                    <ComboBox
                                                        key={`notification-${notificationStream}-${test.updated}`}
                                                        styles={{root: {width: 150, height: 24}}}
                                                        placeholder="none"
                                                        autoComplete="on"
                                                        options={notificationOptions}
                                                        text={notification}
                                                        onChange={(_1, option) => { test.setNotification(notificationStream, option?.data as string | undefined); onUpdateItem(test); }}
                                                        title={notification}
                                                    />
                                                    {!!notificationReportChannel &&
                                                        <Link style={{padding: '0px 5px'}} title="open target channel" onClick={() => { getNotificationReportLinkAsync().then(link => link && window.open(link, '_blank')); }} disabled={deepLinkState.notification.isFetching}>
                                                            {!deepLinkState.notification.isFetching && <FontIcon iconName={notificationIcon} style={{fontSize: 17, paddingRight: 4}} />}
                                                            {!!deepLinkState.notification.isFetching && <Spinner style={{width: 24}} size={SpinnerSize.small} />}
                                                        </Link>
                                                    }
                                                    {!notificationReportChannel &&
                                                        <Stack style={{padding: '0px 5px'}}><FontIcon iconName={notificationIcon} style={{fontSize: 17, paddingRight: 4}} /></Stack>
                                                    }
                                                </Stack>
                                            }
                                        </Stack>
                                        <MuteNotificationControl test={test} stream={notificationStream} onUpdateItem={onUpdateItem} />
                                    </Stack>
                                </Stack>

                            </Stack>
                        </Stack>

                        <Stack tokens={{childrenGap: 4}}>
                            <Stack style={{padding: '4px 12px', backgroundColor: booleanColors.get(test.underAudit)}}>
                                <Stack horizontal tokens={{childrenGap: 6}} verticalAlign="center">
                                    <Toggle
                                        key={`under-audit-${test.updated}`}
                                        label="Under Audit"
                                        checked={test.underAudit}
                                        onChange={(_, checked) => {test.underAudit = !!checked}}
                                        inlineLabel
                                        onText="Yes" offText="No"
                                    />
                                    <Stack horizontal horizontalAlign="start" tokens={{childrenGap: 6}}>
                                        <Label>Last date: </Label>
                                        <DatePicker
                                            key={`last-audit-${test.updated}`}
                                            styles={{root: { width: 150 }}}
                                            placeholder="Select a date... "
                                            value={test.lastAuditDate}
                                            onSelectDate={(date) => test.lastAuditDate = (date ?? undefined)}
                                        />
                                    </Stack>
                                </Stack>
                                <EditableTextField
                                    key={`notes-${test.updated}`}
                                    label="Notes"
                                    text={test.notes}
                                    onChange={(value) => test.notes = value}
                                    multiline
                                    placeholder="add notes"
                                    loaded={handler.queryAuditsLoading}
                                />
                            </Stack>
                            
                            <Stack horizontal horizontalAlign="end" verticalAlign="center" tokens={{childrenGap: 6}} style={{cursor: 'default'}} grow>
                                {!!test.user &&
                                    <Stack horizontal verticalAlign="center" tokens={{childrenGap: 6}} >
                                        <Label style={{fontSize: 12}}>Last update by: </Label>
                                        <TooltipHost content={`on ${getShortNiceTime(test.userInputDate)}`} delay={TooltipDelay.zero}>
                                            <Stack style={{...healthStyles.userTag, padding: '1px 7px'}} verticalAlign="center" horizontal>
                                                <Text variant="small" style={{color:textEmphasisColor(), whiteSpace: 'nowrap'}}>{usersInfoCache.getInfo(test.user)?.name ?? <Spinner size={SpinnerSize.xSmall} />}</Text>
                                            </Stack>
                                        </TooltipHost>
                                    </Stack>
                                }
                                {!test.user && <Text style={{color: textEmphasisColor()}} variant="small">no user update</Text>}
                                <Link href={`/test-automation/log/${test.nameRef.id}`} target="_blank" title="open audit history">
                                    <FontIcon iconName="TimeEntry" style={{cursor: 'pointer', fontSize: 17, padding: 2}}/>
                                </Link>
                            </Stack>
                        </Stack>

                    </Stack>

                        <Stack tokens={{childrenGap: 16}}>
                            <Stack style={{paddingLeft: 12}} tokens={{childrenGap: 16}}>
                                <Stack horizontal tokens={{childrenGap: 12}} verticalAlign="center">
                                    <Stack style={styles.streamBadge} horizontalAlign="center">
                                        <Text variant="small">{projectStore.streamById(streams.current)?.fullname ?? streams.current}</Text>
                                    </Stack>
                                    <Stack style={{cursor: 'default'}}>{renderHealthBadge(test, 75)}</Stack>
                                    <Stack style={{...healthStyles.badge, backgroundColor: cadenceColors.get(test.cadence)}} verticalAlign="center">
                                        <Text title="Cadence">{test.cadence}</Text>
                                    </Stack>
                                    {test.timings && <TestHealthTimes test={test} />}
                                </Stack>
                                <Stack horizontal tokens={{childrenGap: 16}}>
                                    <Stack style={{backgroundColor: booleanColors.get(false), width: 6, borderRadius: 3}}></Stack>
                                    {hasResults && <TestHistoryGraphWidget test={test.nameRef} stream={streams.current} commonMetaKeys={commonMetaKeys} handler={handler} onClick={onDetailsClick} />}
                                    {!hasResults &&
                                        <Stack horizontalAlign='center' style={{ padding: 4 }}>
                                            <Text style={{ fontSize: 12 }}>No Results</Text>
                                        </Stack>
                                    }
                                </Stack>
                            </Stack>
                            <Stack style={{paddingLeft: 12}} tokens={{childrenGap: 16}}>
                                <Stack horizontal tokens={{childrenGap: 12}} verticalAlign="center">
                                    <Stack style={{width: 200}}>
                                        <StreamSelector streams={availableStreams} selected={streams.toCompare} onClick={onClickStream} />
                                    </Stack>
                                    {!!testHealthToCompare && <Stack style={{cursor: 'default'}}>{renderHealthBadge(testHealthToCompare, 75)}</Stack>}
                                    {!!testHealthToCompare && 
                                        <Stack style={{...healthStyles.badge, backgroundColor: cadenceColors.get(testHealthToCompare.cadence)}} verticalAlign="center">
                                            <Text title="Cadence">{testHealthToCompare.cadence}</Text>
                                        </Stack>
                                    }
                                    {!!testHealthToCompare && testHealthToCompare.timings && <TestHealthTimes test={testHealthToCompare} />}
                                </Stack>
                                <Stack horizontal tokens={{childrenGap: 16}}>
                                    <Stack style={{backgroundColor: booleanColors.get(false), width: 6, borderRadius: 3}}></Stack>
                                    {!streams.toCompare && !handler.subQueryLoading &&
                                        <Stack style={{minHeight: 40}} verticalAlign="center"><Text>select a stream</Text></Stack>
                                    }
                                    {!!streams.toCompare && !!testHealthToCompare && compareHasResults &&
                                        <TestHistoryGraphWidget test={test.nameRef} stream={streams.toCompare} commonMetaKeys={commonMetaKeys} handler={handler} onClick={onDetailsClick} />
                                    }
                                    {!!streams.toCompare && (!testHealthToCompare || !compareHasResults) &&
                                        <Stack horizontalAlign='center' style={{ padding: 4 }}>
                                            <Text style={{ fontSize: 12 }}>No Results</Text>
                                        </Stack>
                                    }
                                    {handler.subQueryLoading &&
                                        <Stack horizontalAlign='center' style={{ padding: 12}} tokens={{ childrenGap: 10 }} horizontal>
                                            <Text style={{ fontSize: 12 }}>Loading Data</Text>
                                            <Spinner size={SpinnerSize.small} />
                                        </Stack>
                                    }
                                </Stack>
                            </Stack>
                        </Stack>

                    { (handler.queryAuditsLoading || handler.queryRecipesLoading) &&
                        <Stack horizontalAlign='center' style={{ width: "100%", position: "absolute", top: 0 }} tokens={{childrenGap: 8}}>
                            <Spinner size={SpinnerSize.large} />
                        </Stack>
                    }
                </Stack>

                    </PivotItem>
                    <PivotItem headerText={issuesTextHeader} itemKey={TestHealthDetailsType.Issues} itemIcon={testHealthDetailsIcons.get(TestHealthDetailsType.Issues)}
                        onRenderItemLink={renderIssuesTabLink} ariaLabel={totalIssues ? `${issuesTextHeader}, ${test.unacknowledgedIssues.length} new, ${test.knownIssues.length} known` : issuesTextHeader}
                        style={{ display: 'flex', flexDirection: 'column', flexGrow: 1, minHeight: 0 }}>

                <Stack grow style={{width: '100%', minHeight: 0}}>
                    <TestIssuesSplitPanel handler={handler} status={testStatus} heightStorageKey="health-pivot" />
                </Stack>

                    </PivotItem>
                </Pivot>
            </Stack>
});

const TestHealthDetailsModal: React.FC<{ test: TestHealthItem, handler: TestDataHandler, onDismiss: () => void, onUpdateItem: (item: TestHealthItem) => void }> = observer(({ test, handler, onDismiss, onUpdateItem }) => {
    const [isCalloutVisible, setCalloutVisible] = useState(false);
    const [isCommitting, setCommitting] = useState(false);

    useEffect(() => {
        clearTimeout(hoverCardsUnblockTimer);
        hoverCardsBlocked = true;
        return () => { hoverCardsUnblockTimer = setTimeout(() => { hoverCardsBlocked = false; }, 500); };
    }, []);

    useEffect(() => {
        if (test.loadStashedTransaction()) {
            onUpdateItem(test);
        }
        // stash changes on clean up
        return () => { if(test.isTransient) { test.stashTransaction(); test.discardTransaction(); onUpdateItem(test); } }
    }, [test]);

    test.subscribeUpdate();

    let title = test.name;
    if (test.displayMeta) title += ` - ${test.displayMeta}`;

    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 4, width: 'calc(100vw - 300px)', hasBeenOpened: false, top: "80px", position: "absolute" } }} onDismiss={() => onDismiss()} >
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack><Text title={test.nameRef.key} style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>Health Details - {title}</Text></Stack>
                    <Stack grow />
                    {test.isTransient &&
                        <Stack style={{ paddingRight: 6 }} title="Commit changes">
                            {!isCommitting &&
                                <IconButton
                                    iconProps={{ iconName: 'Save', style: { fontSize: 16 } }}
                                    ariaLabel="Commit changes"
                                    onClick={() => { setCommitting(true); test.commitTransaction().then(() => { setCommitting(false) }); }}
                                />
                            }
                            {isCommitting &&
                                <Spinner style={{width: 32}} size={SpinnerSize.small} />
                            }
                        </Stack>
                    }
                    {!isCommitting && test.isTransient &&
                        <Stack style={{ paddingRight: 6 }} title="Discard changes">
                            <IconButton
                                iconProps={{ iconName: 'History', style: { fontSize: 14 } }}
                                ariaLabel="Revert changes"
                                onClick={() => { test.discardTransaction(); onUpdateItem(test); }}
                            />
                        </Stack>
                    }
                    <Stack className="Close">
                        <IconButton
                            iconProps={{ iconName: 'Cancel' }}
                            ariaLabel="Close popup modal"
                            onClick={() => { if(test.isTransient) { setCalloutVisible(true) } else { onDismiss(); } }}
                        />
                        {isCalloutVisible &&
                            <FocusTrapCallout
                                target=".Close"
                                style={{padding: '20px 24px', width: 300}}
                                isBeakVisible
                                onDismiss={() => setCalloutVisible(false)}
                            >
                                {!isCommitting &&
                                    <Stack tokens={{childrenGap: 6}}>
                                        <Text block>You have uncommitted changes to this audit.</Text>
                                        <Text block>Do you want to commit them?</Text>
                                        <FocusZone handleTabKey={FocusZoneTabbableElements.all} isCircularNavigation>
                                            <Stack horizontal horizontalAlign="center" verticalAlign="center">
                                                <PrimaryButton 
                                                    iconProps={{ iconName: 'Save', style: { fontSize: 16 } }}
                                                    onClick={() => { setCommitting(true); test.commitTransaction().then(() => { setCommitting(false); setCalloutVisible(false); onDismiss(); }) }}
                                                >Commit</PrimaryButton>
                                                <DefaultButton
                                                    iconProps={{ iconName: 'History', style: { fontSize: 14 } }}
                                                    onClick={() => { test.discardTransaction(); onUpdateItem(test); setCalloutVisible(false); onDismiss(); }}
                                                >Discard</DefaultButton>
                                                <DefaultButton
                                                    onClick={() => { setCalloutVisible(false); }}
                                                >Cancel</DefaultButton>
                                            </Stack>
                                        </FocusZone>
                                    </Stack>
                                }
                                {isCommitting &&
                                    <Stack horizontal>
                                        <Text block>Committing changes...</Text>
                                        <Spinner style={{width: 32}} size={SpinnerSize.small} />
                                    </Stack>
                                }
                            </FocusTrapCallout>
                        }
                    </Stack>
                </Stack>
                <Stack style={{ padding: '4px 8px', overflow: "auto", height: 'calc(100vh - 150px)'} }>
                    <TestHealthView test={test} handler={handler} onUpdateItem={onUpdateItem}/>
                </Stack>
            </Stack>
        </Modal>
});

const getTestHealthItemKey = (item: TestHealthItem) => `test-health-${item.nameRef.id}`;

const onRenderDetailsHeader: IRenderFunction<IDetailsHeaderProps> = (props, defaultRender) => {
    if (!defaultRender) {
        return null;
    }
    return (
        <Sticky stickyPosition={StickyPositionType.Header}>
            {defaultRender(props)}
        </Sticky>
    );
};

export const TestAutomationHealth: React.FC<{ handler: TestDataHandler}> = observer(({ handler }) => {
    testTeamHandler.subscribeToIndexUpdate();
    const [healthDetailsState, setHealthDetailsState] = useState<{test?: TestHealthItem}>({});
    const [healthListState, setHealthListState] = useState<TestHealthListState>({items: [], columns: []});
    const [listQueryLoading, setListQueryLoading] = useState(false);

    const stateRef = useRef(healthListState);
    stateRef.current = healthListState;

    // stream-wide values, the pickers list them all and colors hold across filters
    const updateColorDomains = useCallback((items: TestHealthItem[]) => syncMetaColorDomains(handler, items), [handler]);

    const initHealthListData = useCallback(() => {
        const initItems = getTestHealthItems(handler, handler.stream);
        const initColumns = getHealthColumns(initItems, stateRef.current.columns, (item, subview) => {
            setHealthDetailsState({test: item});
            handler.setSearchParam('health', item.nameRef.id);
            if (subview !== undefined) {
                handler.setSearchParam('subview', subview);
            }
        }, setHealthListState);

        updateColorDomains(initItems);

        const state = {
            items: initItems,
            columns: initColumns
        }
        setHealthListState(state);
        stateRef.current = state;
    }, [handler]);

    const forceListRefresh = () => {
        updateColorDomains(healthListState.items);
        setHealthListState(prev => ({ ...prev, items: healthListState.items.slice() }));
    }

    // initiate data on filtering change
    useEffect(() => {
        setListQueryLoading(true);
        handler.query(handler.stream, true).then(() => {

            initHealthListData();

            // load audit async
            Promise.all([handler.queryAudits(stateRef.current.items.map(i => i.nameRef)), testTeamHandler.query()])
                    .then(() => usersInfoCache.fetchUsersInfo(stateRef.current.items.flatMap(i => i.displayOwners ?? [])))
                    .then((fetchedUsers) => fetchedUsers.length > 0 && setHealthListState((prev) => ({...prev, items: prev.items.slice()})));

            // fetch known test issues for the filtered tests, post aggregation
            const itemsWithFingerprints = stateRef.current.items.filter(i => i.errorFingerprints.size > 0);
            if (itemsWithFingerprints.length) {
                testIssueHandler.query(itemsWithFingerprints.map(i => i.nameRef));
            }
        })
        .catch((reason) => console.error(reason))
        .finally(() => setListQueryLoading(false));

    }, [handler.filterUpdated]);

    useEffect(() => {
        if (testIssueHandler.indexUpdated) {
            stateRef.current.items.forEach(item => item.updateIssues());
            setHealthListState((prev) => ({ ...prev, items: prev.items.slice()}));
        }
    }, [testIssueHandler.indexUpdated]);

    // find health item if not loaded already.
    const testId = handler.getSearchParam('health') as string | undefined;
    useEffect(() => {
        const testHealth = !!testId ? stateRef.current.items.find(i => i.nameRef.id === testId) : undefined;
        setHealthDetailsState({test: testHealth});
    }, [handler.searchUpdated, testId, healthListState.items]);

    return  <Stack grow>
                {!handler.queryAuditsLoading && !listQueryLoading && <TeamHealthStrip handler={handler} items={healthListState.items} />}
                <Stack grow style={{position: "relative"}}>
                {!!healthDetailsState.test &&
                    <TestHealthDetailsModal
                        test={healthDetailsState.test}
                        handler={handler}
                        onDismiss={() => {setHealthDetailsState({}); handler.removeSearchParam('health')}}
                        onUpdateItem={(item: TestHealthItem) => { forceListRefresh(); }}
                    />
                }
                { !handler.queryAuditsLoading && !listQueryLoading &&
                    <ScrollablePane>
                        <DetailsList
                            items={healthListState.items}
                            getKey={getTestHealthItemKey}
                            compact={true}
                            columns={healthListState.columns}
                            isHeaderVisible={true}
                            onRenderDetailsHeader={onRenderDetailsHeader}
                            selectionMode={SelectionMode.none}
                            layoutMode={DetailsListLayoutMode.justified}
                        />
                    </ScrollablePane>
                }
                { !handler.queryAuditsLoading && !listQueryLoading &&
                    <Stack horizontalAlign='end' style={{ position: "absolute", right: 24, top: 8, zIndex: 1000 }} tokens={{childrenGap: 8}}>
                        <ToolsMenu items={healthListState.items} />
                    </Stack>
                }
                { (handler.queryAuditsLoading || listQueryLoading) &&
                    <Stack horizontalAlign='center' style={{ width: "100%", position: "absolute", top: 24 }} tokens={{childrenGap: 8}}>
                        <Text style={{ fontSize: 24 }}>Loading Data</Text>
                        <Spinner size={SpinnerSize.large} />
                    </Stack>
                }
                </Stack>
            </Stack>
});
