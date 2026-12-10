// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { getHordeTheme } from "horde/styles/theme";
import { mergeStyles, mergeStyleSets, Text, ComboBox, IComboBoxOption, SelectableOptionMenuItemType, IContextualMenuProps, IContextualMenuItem, IconButton, IContextualMenuListProps, Stack, Checkbox, FontIcon, Modal, DefaultButton, ScrollablePane, SelectionZone, DetailsList, Selection, DetailsListLayoutMode, SelectionMode, IColumn, PrimaryButton, Label, TextField, MessageBar, MessageBarType, ContextualMenuItemType } from "@fluentui/react";
import { MetadataRef, PhaseSessionResult, TestDataHandler, TestNameRef, TestPhaseStatus, TestSessionDetails, TestSessionResult } from "./testData";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { memo, useCallback, useEffect, useMemo, useRef, useState } from "react";
import { TestOutcome, TestPhaseOutcome } from "./api";
import { PhaseHistoryGraph } from "./phaseHistoryGraph";
import { projectStore } from "horde/backend/ProjectStore";
import { getHordeStyling } from "horde/styles/Styles";

import { GetUserResponse } from "horde/backend/Api";
import { action, makeObservable, observable } from "mobx";
import { UserSelect } from "horde/components/UserSelect";
import { Markdown } from "horde/base/components/Markdown";
import { useNavigate } from "react-router-dom";
import { handleLinkClick } from "./testAutomationLinks";
import { NO_OTHER_STREAM_TEXT, streamMenuItems } from "./streamMenu";

import * as d3 from "d3";

// fingerprints on passed phases are stale and must not count
export const isFailureOutcome = (outcome: TestPhaseOutcome) =>
    outcome !== TestPhaseOutcome.Success && outcome !== TestPhaseOutcome.NotRun && outcome !== TestPhaseOutcome.Skipped;

export type PhaseSessionCallback = (session: PhaseSessionResult) => void;

export const styles = {
    labelSmall: {
        fontSize: 12,
        fontWeight: "bold"
    },
    textSmall: {
        fontSize: 12
    },
    textLarge: {
        fontSize: 24
    },
    defaultButton: {
        backgroundColor: "#035ca1"
    },
    defaultFilter: {
        backgroundColor: "#0078d4"
    },
    highlightFilter: {
        backgroundColor: "#2a95e8ff"
    },
    defaultCheckbox: {
        root: {
            height: 15
        },
        text: {
            fontSize: 11,
            marginLeft: 0,
            lineHeight: 15
        },
        checkbox: {
            height: 15,
            width: 15
        }
    },
    icon: {
        cursor: "default",
        height: 15,
        paddingTop: 1
    },
    stripes: {
        backgroundImage: 'repeating-linear-gradient(-45deg, rgba(255, 255, 255, .2) 25%, transparent 25%, transparent 50%, rgba(255, 255, 255, .2) 50%, rgba(255, 255, 255, .2) 75%, transparent 75%, transparent)',
    },
    streamBadge: {
        width: 200,
        height: 24,
        backgroundColor: "#8e8e8e48",
        padding: '3px 16px',
        borderRadius: 6
    }
}

let _styles: any;

export const getStyles = () => {

    const border = `1px solid ${dashboard.darktheme ? "#2D2B29" : "#EDEBE9"}`;
    const highlight = dashboard.darktheme ? "brightness(1.2)" : "brightness(0.9)";
    const textEmphasisColor = dashboard.darktheme? "#ffffff57" : "#00000057";

    const styles = _styles ?? mergeStyleSets({
        // the dark theme's row rules hide Fluent's selected background; forced-colors keeps Fluent's Highlight
        selectableRows: {
            selectors: dashboard.darktheme ? {
                '@media screen and (forced-colors: none)': {
                    selectors: {
                        '.ms-DetailsRow.is-selected': { background: getHordeTheme().palette.neutralLight },
                        '.ms-DetailsRow.is-selected:hover': { background: "#565656" }
                    }
                }
            } : undefined
        },
        list: {
            selectors: {
                'a': {
                    height: "unset !important",
                },
                '.ms-List-cell': {
                    borderTop: border,
                    borderRight: border,
                    borderLeft: border
                },
                '.ms-List-cell:nth-last-child(-n + 1)': {
                    borderBottom: border
                },
                ".ms-DetailsRow #artifactview": {
                    opacity: 0
                },
                ".ms-DetailsRow:hover #artifactview": {
                    opacity: 1
                },
            }
        },
        editable: {
            selectors: {
                '> .Edit': {
                    backgroundColor: "#67676748",
                    visibility: 'hidden',
                    cursor: 'pointer'
                },
                '> .Edit:hover': {
                    filter: highlight,
                },
                ':hover > .Edit': {
                    visibility: 'visible'
                }
            }
        },
        placeholder: {
            color: textEmphasisColor
        },
   });

   _styles = styles;

   return styles;
}

let _statusColors: Map<StatusColor, string> | undefined;
export const getStatusColors = (): Map<StatusColor, string> => {
    _statusColors = _statusColors ?? (() => {
        const dashboardStatusColors = dashboard.getStatusColors();
        return new Map<StatusColor, string>([
                [StatusColor.Success, dashboardStatusColors.get(StatusColor.Success)!],
                [StatusColor.Warnings, dashboardStatusColors.get(StatusColor.Warnings)!],
                [StatusColor.Failure, dashboardStatusColors.get(StatusColor.Failure)!],
                [StatusColor.Skipped,  dashboard.darktheme ? "#c5c4c3ff" : "rgb(62, 62, 62)"],
                [StatusColor.Unspecified, dashboardStatusColors.get(StatusColor.User1)!],
                [StatusColor.Waiting, dashboardStatusColors.get(StatusColor.Waiting)!]
            ]);
    })();
    return _statusColors;
}

export const statusTexts = new Map<string, string>([
    [TestOutcome.Success, "Passed"],
    [TestPhaseOutcome.Warning, "With Warning"],
    [TestOutcome.Failure, "Failure"],
    [TestOutcome.Skipped, "Skipped"],
    [TestOutcome.Unspecified, "Catastrophic"]
]);

export const countOf = (count: number, noun: string) => `${count} ${noun}${Math.abs(count) === 1 ? "" : "s"}`;
export const failuresText = (count: number) => countOf(count, statusTexts.get(TestOutcome.Failure)!);
// "Catastrophic" is an adjective and takes no plural
export const catastrophicText = (count: number) => `${count} ${statusTexts.get(TestOutcome.Unspecified)}`;

export enum TestViewType {
    /// The summary view
    Summary = "0",
    /// The health view
    Health = "1"
}

export const testViewIcons = new Map<TestViewType, string>([
    [TestViewType.Summary, "ShowResults"],
    [TestViewType.Health, "Health"]
]);

export enum TestHealthDetailsType {
    /// Test Health Trends
    Trends = "0",
    /// Test Health Issues
    Issues = "1"
}

export const testHealthDetailsIcons = new Map<TestHealthDetailsType, string>([
    [TestHealthDetailsType.Trends, "Health"],
    [TestHealthDetailsType.Issues, "Bug"]
]);

export enum TestNotificationState {
    /// No notification workflow for the stream
    NotSet,
    /// Notifications muted for the stream, whatever the workflow
    Muted,
    /// A notification workflow is set for the stream
    Set
}

export const testNotificationIcons = new Map<TestNotificationState, string>([
    [TestNotificationState.NotSet, "Chat"],
    [TestNotificationState.Muted, "MuteChat"],
    [TestNotificationState.Set, "MessageFill"]
]);

export const testNotificationOrders = new Map<TestNotificationState, number>([
    [TestNotificationState.NotSet, 0],
    [TestNotificationState.Muted, 1],
    [TestNotificationState.Set, 2]
]);

export const testNotificationLabels = new Map<TestNotificationState, string>([
    [TestNotificationState.NotSet, "Not set"],
    [TestNotificationState.Muted, "Muted in this stream"],
    [TestNotificationState.Set, "Enabled"]
]);

export const getTestNotificationState = (test: { notification?: string, isNotificationMuted: boolean }): TestNotificationState =>
    test.isNotificationMuted ? TestNotificationState.Muted : !!test.notification ? TestNotificationState.Set : TestNotificationState.NotSet;

export const MultiOptionChooser: React.FC<{options: IComboBoxOption[], initialSelection: string[], updateKeys: (selectedKeys: string[]) => void, placeholder?: string, style?: any, disabled?: boolean, liveUpdate?: boolean }> = ({ options, initialSelection, updateKeys, placeholder, style, disabled, liveUpdate }) => {
    const [selection, setSelection] = useState<string[]>(initialSelection);
    const optionsWithSelectAll = [...options];

    useEffect(() => {
        // keep input selection in sync
        if (selection.toString() !== initialSelection.toString()) {
            setSelection(initialSelection);
        }
    }, [initialSelection]);

    if (selection.length === options.length) {
        selection.push('selectAll');
    }

    optionsWithSelectAll.unshift({ key: 'selectAll', text: 'Select All', itemType: SelectableOptionMenuItemType.SelectAll });

    return <ComboBox styles={{ root: style }} placeholder={placeholder ?? "None"} selectedKey={selection} multiSelect options={optionsWithSelectAll} disabled={disabled}
        onChange={(_, option) => {
            if (option) {
                if (option.itemType === SelectableOptionMenuItemType.SelectAll) {
                    const all = option.selected? optionsWithSelectAll.map((o) => o.key as string) : [];
                    setSelection(all);
                    liveUpdate && updateKeys(all.filter((k) => k !== 'selectAll'));
                    return;
                }
                const key = option.key as string;
                const index = selection.indexOf(key);
                if (index === -1 && option.selected) {
                    selection.push(key);
                } else if (index >= 0 && !option.selected) {
                    selection.splice(index, 1);
                }
                setSelection([...selection]);
                liveUpdate && updateKeys(selection.filter((k) => k !== 'selectAll'));
            }
        }}
        onMenuDismissed={() => {
            if (liveUpdate) return;
            updateKeys(selection.filter((k) => k !== 'selectAll'));
        }} />
};

export type StatusBarStack = {
    value: number,
    title?: string,
    titleValue?: string,
    color?: string,
    onClick?: () => void,
    stripes?: boolean,
}

export const StatusBar = (stack: StatusBarStack[], width: number, height: number, basecolor?: string, style?: any): JSX.Element => {

    stack = stack.filter(s => s.value > 0);

    const mainTitle = stack.map((item) => {
        return !item.titleValue ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
    }).join(' ');

    return (
        <div className={mergeStyles({ backgroundColor: basecolor, width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
            {stack.map((item) => <span key={item.title!}
                onClick={item.onClick}
                style={{
                    width: `${item.value}%`, height: '100%',
                    backgroundColor: item.color,
                    display: 'block',
                    cursor: item.onClick ? 'pointer' : 'inherit',
                    backgroundSize: `${height * 2}px ${height * 2}px`,
                    backgroundImage: item.stripes ? styles.stripes.backgroundImage : undefined
                }} />)}
        </div>
    );
}

export const SessionStatusBar = (session: TestSessionResult | TestSessionDetails, width: number, height: number): JSX.Element | undefined => {
    const sessionTotalCount = session.phasesSucceededCount + session.phasesFailedCount + session.phasesUnspecifiedCount;
    const metaFailedFactor = Math.ceil(session.phasesFailedCount / (sessionTotalCount || 1) * 50) / 50;
    const metaUnspecifiedFactor = Math.ceil(session.phasesUnspecifiedCount / (sessionTotalCount || 1) * 50) / 50;

    const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && metaFailedFactor < 1 && metaUnspecifiedFactor < 1;
    if (!bDisplayBar) return undefined

    const statusColors = getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: metaUnspecifiedFactor * 100,
            title: statusTexts.get(TestOutcome.Unspecified),
            titleValue: `${ Math.ceil(session.phasesUnspecifiedCount / (sessionTotalCount || 1) * 100)}%`,
            color: statusColors.get(StatusColor.Unspecified)!,
            stripes: true
        },
        {
            value: metaFailedFactor * 100,
            title: statusTexts.get(TestOutcome.Failure),
            titleValue: `${ Math.ceil(session.phasesFailedCount / (sessionTotalCount || 1) * 100)}%`,
            color: statusColors.get(StatusColor.Failure)!,
            stripes: true
        }
    ];

    return StatusBar(stack, width, height, statusColors.get(StatusColor.Success)!, { margin: '3px !important' });
}

export const StatusPie = (stack: StatusBarStack[], radius: number, style?: any): JSX.Element => {

    const width = radius * 2;
    const height = width;

    stack = stack.filter(s => s.value > 0);
    let offset = 0;
    const stackOffsets = stack.map(s => {
        const stepOffset = offset;
        offset += s.value;
        return stepOffset;
    });

    const mainTitle = stack.map((item) => {
        return item.titleValue === undefined ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
    }).join(' ');

    return (
        <div className={mergeStyles({ width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
            <svg width={width} height={height} viewBox={`0 0 64 64`}>
                {stack.map((item, index) => <circle key={item.title!} r="25%" cx="50%" cy="50%" strokeWidth="50%" transform={`rotate(-90) translate(-64)`} fill="transparent"
                                        stroke={item.color}
                                        strokeDashoffset={`-${stackOffsets[index]}`}
                                        strokeDasharray={`${item.value} 100`}
                                        onClick={item.onClick} />)
                }
            </svg>
        </div>
    );
}

export const SessionStatusPie = (session: TestSessionResult, radius: number): JSX.Element | undefined => {
    const sessionTotalCount = session.phasesSucceededCount + session.phasesFailedCount + session.phasesUnspecifiedCount;
    const metaFailedFactor = Math.ceil(session.phasesFailedCount / (sessionTotalCount || 1) * 100) / 100;
    const metaUnspecifiedFactor = Math.ceil(session.phasesUnspecifiedCount / (sessionTotalCount || 1) * 100) / 100;

    const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && (metaFailedFactor + metaUnspecifiedFactor) < 1;
    if (!bDisplayBar) return;

    const statusColors = getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: metaUnspecifiedFactor * 100,
            title: statusTexts.get(TestOutcome.Unspecified),
            color: statusColors.get(StatusColor.Unspecified)!
        },
        {
            value: metaFailedFactor * 100,
            title: statusTexts.get(TestOutcome.Failure),
            color: statusColors.get(StatusColor.Failure)!
        },
        {
            value: (1 - (metaFailedFactor + metaUnspecifiedFactor)) * 100,
            title: statusTexts.get(TestOutcome.Success),
            color: statusColors.get(StatusColor.Success)!
        }
    ];

    return StatusPie(stack, radius);
}

// value: the radius of the disc as a fraction of the full one
export type ConcentricDisc = { value: number, name: string, color: string };

// a small share of failures still shows
const clampMinShare = (x: number) => x !== 0 && x <= 0.3 ? 0.3 : x;

// the discs of a concentric status circle, outermost first, each sized by its share of the phases in steps of a fifth
export const concentricStatusDiscs = (succeeded: number, failed: number, unspecified: number): ConcentricDisc[] => {
    const total = succeeded + failed + unspecified;
    const failedFactor = Math.ceil(clampMinShare(failed / (total || 1)) * 5) / 5;
    const unspecifiedFactor = Math.ceil(clampMinShare(unspecified / (total || 1)) * 5) / 5;
    const successFactor = Math.max(0, 1 - (failedFactor + unspecifiedFactor));

    const statusColors = getStatusColors();

    return [
        {
            value: successFactor && 1,
            name: statusTexts.get(TestOutcome.Success)!,
            color: statusColors.get(StatusColor.Success)!
        },
        {
            value: unspecifiedFactor && ((successFactor && (failedFactor + unspecifiedFactor)) || 1),
            name: statusTexts.get(TestOutcome.Unspecified)!,
            color: statusColors.get(StatusColor.Unspecified)!
        },
        {
            value: failedFactor,
            name: statusTexts.get(TestOutcome.Failure)!,
            color: statusColors.get(StatusColor.Failure)!
        }
    ];
}

type StatusConcentricCircleProps = { succeeded: number, failed: number, unspecified: number, radius: number };

export const StatusConcentricCircle: React.FC<StatusConcentricCircleProps> = ({ succeeded, failed, unspecified, radius }) => {
    const size = radius * 2;
    return <svg width={size} height={size} viewBox={`${-radius} ${-radius} ${size} ${size}`} style={{ flexShrink: 0 }} aria-hidden="true">
        {concentricStatusDiscs(succeeded, failed, unspecified).filter(d => d.value > 0).map(d =>
            <circle key={d.name} data-status-disc={d.name} r={radius * d.value} fill={d.color} />)}
    </svg>;
}

export const PhasesStatusPie = (phases: TestPhaseStatus[], radius: number): JSX.Element | undefined => {
    const totalCount = phases.length || 1;
    let phasesFailedCount = 0;
    let phasesUnspecifiedCount = 0;
    let phasesSkippedCount = 0
    phases.forEach(p => {
        switch (p.outcome) {
            case TestPhaseOutcome.Skipped:
                ++phasesSkippedCount;
                break;
            case TestPhaseOutcome.Failed:
                ++phasesFailedCount;
                break;
            case TestPhaseOutcome.Interrupted:
            case TestPhaseOutcome.Unknown:
            case TestPhaseOutcome.NotRun:
                ++phasesUnspecifiedCount;
                break;
        }
    });

    const failedFactor = Math.ceil(phasesFailedCount / totalCount * 100) / 100;
    const unspecifiedFactor = Math.ceil(phasesUnspecifiedCount / totalCount * 100) / 100;
    const skippedFactor = Math.ceil(phasesSkippedCount / totalCount * 100) / 100;

    const stack: StatusBarStack[] = [
        {
            value: unspecifiedFactor * 100,
            title: statusTexts.get(TestOutcome.Unspecified),
            color: getPhaseOutcomeColor(TestPhaseOutcome.Interrupted)!
        },
        {
            value: skippedFactor * 100,
            title: statusTexts.get(TestOutcome.Skipped),
            color: getPhaseOutcomeColor(TestPhaseOutcome.Skipped)!
        },
        {
            value: failedFactor * 100,
            title: statusTexts.get(TestOutcome.Failure),
            color: getPhaseOutcomeColor(TestPhaseOutcome.Failed)!
        },
        {
            value: (1 - (failedFactor + unspecifiedFactor + skippedFactor)) * 100,
            title: statusTexts.get(TestOutcome.Success),
            color: getPhaseOutcomeColor(TestPhaseOutcome.Success)!
        }
    ];

    return StatusPie(stack, radius);
}

export const PhaseValues = (phases: TestPhaseStatus[], style?: any): JSX.Element => {
    let phasesFailedCount = 0;
    let phasesUnspecifiedCount = 0;
    let phasesSkippedCount = 0
    phases.forEach(p => {
        switch (p.outcome) {
            case TestPhaseOutcome.Skipped:
                ++phasesSkippedCount;
                break;
            case TestPhaseOutcome.Failed:
                ++phasesFailedCount;
                break;
            case TestPhaseOutcome.Interrupted:
            case TestPhaseOutcome.Unknown:
            case TestPhaseOutcome.NotRun:
                ++phasesUnspecifiedCount;
                break;
        }
    });

    const border = `1px solid ${dashboard.darktheme ? "#ffffff3f" : "#0000003f"}`;
    const background = dashboard.darktheme ? "#ffffff0f" : "#0000000f";
    return <Stack horizontal style={style} tokens={{childrenGap: 3}}>
                <Text style={{color: getPhaseOutcomeColor(TestPhaseOutcome.Interrupted), whiteSpace: 'nowrap', border: border, borderRadius: '5px', padding: '0px 4px', background: background}} title={statusTexts.get(TestOutcome.Unspecified)}>{statusTexts.get(TestOutcome.Unspecified)?.at(0)}: {phasesUnspecifiedCount}</Text>
                <Text style={{color: getPhaseOutcomeColor(TestPhaseOutcome.Failed), whiteSpace: 'nowrap', border: border, borderRadius: '5px', padding: '0px 4px', background: background}} title={statusTexts.get(TestOutcome.Failure)}>{statusTexts.get(TestOutcome.Failure)?.at(0)}: {phasesFailedCount}</Text>
                <Text style={{color: getPhaseOutcomeColor(TestPhaseOutcome.Skipped), whiteSpace: 'nowrap', border: border, borderRadius: '5px', padding: '0px 4px', background: background}} title={statusTexts.get(TestOutcome.Skipped)}>{statusTexts.get(TestOutcome.Skipped)?.at(0)}: {phasesSkippedCount}</Text>
            </Stack>
}

export const SessionValues = (session: TestSessionResult, style?: any): JSX.Element => {
    const statusColors = getStatusColors();
    return <Text style={style}>
                {!!session.phasesUnspecifiedCount && <span style={{color: statusColors.get(StatusColor.Unspecified)}}> {statusTexts.get(TestOutcome.Unspecified)}: {session.phasesUnspecifiedCount}</span>}
                {!!session.phasesFailedCount && <span style={{color: statusColors.get(StatusColor.Failure)}}> {statusTexts.get(TestOutcome.Failure)}: {session.phasesFailedCount}</span>}
                {!!session.phasesSucceededCount && <span style={{color: statusColors.get(StatusColor.Success)}}> {statusTexts.get(TestOutcome.Success)}: {session.phasesSucceededCount}</span>}
            </Text>
}

export const getPhaseSessionStatusColor = (phase: PhaseSessionResult | TestPhaseStatus) => {
    const outcome = phase.outcome === TestPhaseOutcome.Success && phase.hasWarning? TestPhaseOutcome.Warning : phase.outcome;
    return getPhaseOutcomeColor(outcome);
}

export const getTestSessionStatusColor = (test: TestSessionResult | TestSessionDetails) => {
    const statusColors = getStatusColors();
    let color = statusColors.get(StatusColor.Success);
    if (test.outcome === TestOutcome.Failure) {
        color = statusColors.get(StatusColor.Failure);
    } else if (test.outcome === TestOutcome.Unspecified) {
        color = statusColors.get(StatusColor.Unspecified);
    }

    return color;
}

const isTestSessionResult = (item: TestSessionResult | PhaseSessionResult): item is TestSessionResult => {
    return !!(item as TestSessionResult).nameRef;
}

export const getSessionColor = (item: TestSessionResult | PhaseSessionResult) => {
    if(isTestSessionResult(item)) {
        return getTestSessionStatusColor(item);
    } else {
        return getPhaseSessionStatusColor(item);
    }
}

export const PhaseHistoryGraphWidget: React.FC<{test: TestNameRef, phaseKey: string, meta: MetadataRef, streamId: string, sessionId?: string, handler: TestDataHandler, onClick: PhaseSessionCallback, withoutHeader?: boolean, reverse?: boolean}> = memo(({ test, phaseKey, meta, streamId, sessionId, handler, onClick, withoutHeader, reverse }) => {
    const [container, setContainer] = useState<HTMLDivElement | null>(null);
    const [state, setState] = useState<{ graph?: PhaseHistoryGraph }>({});

    useEffect(() => {
        const graph = new PhaseHistoryGraph(test, phaseKey, streamId, handler, onClick);
        setState({ graph: graph });
        return () => graph.dispose();
    }, [test, phaseKey, streamId, onClick]);

    useEffect(() => {
        // refresh on meta or sessionId update
        try {
            container && state.graph?.render(container, meta, sessionId, withoutHeader, reverse);
        } catch (err) {
            console.error(err);
        }
    }, [container, state, meta, sessionId, withoutHeader, reverse])

    if (!state.graph) {
        return null;
    }

    const graph_container_id = `test_history_graph_container_${test!.id}_${meta.id}_${phaseKey}_${streamId}`;

    return <div id={graph_container_id} className="phase-history" style={{ userSelect: "none", position: "relative" }} ref={(ref: HTMLDivElement) => setContainer(ref)}/>
});

export const PhaseViewLink: React.FC<{ href: string, onNavigate?: () => void, title?: string, style?: React.CSSProperties, className?: string, children?: React.ReactNode }> = ({ href, onNavigate, title, style, className, children }) => {
    const navigate = useNavigate();
    return <a href={href} title={title} style={style} className={className}
        onClick={(ev) => handleLinkClick(ev, () => onNavigate ? onNavigate() : navigate(href))}>{children}</a>;
};

const EDITED_STREAM_TEXT = "edited";

export const getStreamOptions = (streams: string[], onClick: (stream: string) => void, selected?: string, emptyText?: string, edited?: string[]): IContextualMenuProps => {
    const projectItems: Map<string, Map<string, IContextualMenuItem[]>> = new Map();
    let selectable = 0;

    projectStore.projects.sort(
        (a, b) => a.order - b.order
    ).forEach(p => {
        p.categories?.forEach(category => {
            category.streams.forEach(a => {
                if (!category.showOnNavMenu || !streams.includes(a)) return;

                const projectName = p.name ?? 'Unknown';
                if (!projectItems.has(projectName)) {
                    projectItems.set(projectName, new Map());
                }

                const categoryItems = projectItems.get(projectName)!;
                if (!categoryItems.has(category.name)) {
                    categoryItems.set(category.name, []);
                }

                if (a !== selected) selectable++;
                categoryItems.get(category.name)?.push({
                    key: `streams_${projectStore.streamById(a)?.fullname}`,
                    text: projectStore.streamById(a)?.name ?? a,
                    secondaryText: edited?.includes(a) ? EDITED_STREAM_TEXT : undefined,
                    onClick: () => onClick(a),
                    disabled: a === selected
                });
            });
        });
    });

    const options: IContextualMenuItem[] = projectItems.entries().map(
        ([name, categories]) => {
            // if more than one catergory and more than 8 streams overall, do a full break down of the catergories
            const hasCategoriesAndManyItems = categories.size > 1 && categories.values().map(c => c.length).reduce((acc, l) => acc + l, 0) > 8;
            return {
                key: `project_${name}`,
                text: name,
                subMenuProps: {
                    shouldFocusOnMount: true,
                    subMenuHoverDelay: 0,
                    items: (
                        hasCategoriesAndManyItems ?
                            categories.entries().map(
                                ([cat, items]) => {
                                    return {
                                        key: `category_${cat}`,
                                        text: cat,
                                        subMenuProps: {
                                            shouldFocusOnMount: true,
                                            subMenuHoverDelay: 0,
                                            items: items
                                        }
                                    }
                            }).toArray()
                            : categories.values().toArray().flat())
                }
            }
    }).toArray();

    return {
            shouldFocusOnMount: true,
            subMenuHoverDelay: 0,
            items: emptyText ? streamMenuItems(options, selectable, emptyText) : options,
        };
}

export type ICheckListOption = IContextualMenuItem & {
    checked: boolean,
    color?: string,
}

export const getPhaseOutcomeColor = (outcome: TestPhaseOutcome) => {
    const statusColors = getStatusColors();
    let color = statusColors.get(StatusColor.Waiting)!;
    switch(outcome) {
        case TestPhaseOutcome.Skipped:
            color = statusColors.get(StatusColor.Skipped)!;
            break;
        case TestPhaseOutcome.Failed:
            color = statusColors.get(StatusColor.Failure)!;
            break;
        case TestPhaseOutcome.Success:
            color = statusColors.get(StatusColor.Success)!;
            break;
        case TestPhaseOutcome.Warning:
            color = statusColors.get(StatusColor.Warnings)!;
            break;
        case TestPhaseOutcome.Interrupted:
            color = statusColors.get(StatusColor.Unspecified)!;
            break;
    }

    return color;
}

export const getPhaseOutcomeRate = (outcome: TestPhaseOutcome) => {
    let rate = 0;
    switch(outcome) {
        case TestPhaseOutcome.Skipped:
            rate = 3;
            break;
        case TestPhaseOutcome.NotRun:
            rate = 4;
            break;
        case TestPhaseOutcome.Failed:
            rate = 5;
            break;
        case TestPhaseOutcome.Success:
            rate = 1;
            break;
        case TestPhaseOutcome.Warning:
            rate = 2;
            break;
        case TestPhaseOutcome.Interrupted:
            rate = 6;
            break;
    }

    return rate;
}

// tracks the highest ranked outcome and every metadata that produced it
export class TestPhaseOutcomeResult {
    outcome: TestPhaseOutcome = TestPhaseOutcome.Unknown;
    metadata: MetadataRef[] = [];

    add(outcome: TestPhaseOutcome, meta?: MetadataRef) {
        // Unknown is ignored, NotRun is a real outcome
        if (outcome === TestPhaseOutcome.Unknown) return;
        const rate = getPhaseOutcomeRate(outcome);
        const best = this.outcome === TestPhaseOutcome.Unknown ? -1 : getPhaseOutcomeRate(this.outcome);
        if (rate > best) {
            this.outcome = outcome;
            this.metadata = meta ? [meta] : [];
        } else if (rate === best && outcome === this.outcome && meta && !this.metadata.includes(meta)) {
            this.metadata.push(meta);
        }
    }
}

export const PlatformTags: React.FC<{ metadata?: MetadataRef[] }> = ({ metadata }) => {
    const platforms = useMemo(() => Array.from(new Set((metadata ?? []).map(m => m.getValue('Platform') || m.getValues().at(0)).filter((p): p is string => !!p))), [metadata]);
    if (!platforms.length) return null;
    return <Text style={{ userSelect: 'none', textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 200 }} title={platforms.join(', ')}>{platforms.join(', ')}</Text>;
}

export const getPhaseOutcomeOptions = (): ICheckListOption[] => {
    return [
        {
            key: TestPhaseOutcome.Interrupted,
            text: statusTexts.get(TestOutcome.Unspecified),
            checked: true,
            color: getPhaseOutcomeColor(TestPhaseOutcome.Interrupted)
        },
        {
            key: TestPhaseOutcome.Failed,
            text: statusTexts.get(TestOutcome.Failure),
            checked: true,
            color: getPhaseOutcomeColor(TestPhaseOutcome.Failed)
        },
        {
            key: TestPhaseOutcome.Success,
            text: statusTexts.get(TestOutcome.Success),
            checked: true,
            color: getPhaseOutcomeColor(TestPhaseOutcome.Success)
        },
        {
            key: TestPhaseOutcome.Warning,
            text: statusTexts.get(TestPhaseOutcome.Warning),
            checked: true,
            color: getPhaseOutcomeColor(TestPhaseOutcome.Warning)
        },
        {
            key: TestPhaseOutcome.Skipped,
            text: statusTexts.get(TestOutcome.Skipped),
            checked: true,
            color: getPhaseOutcomeColor(TestPhaseOutcome.Skipped)
        },
    ]
}

export interface IPhaseFilter {
    isMatch(names: string[], outcomes?: Set<TestPhaseOutcome>, tags?: string[], errorFingerprints?: string[]): boolean;
}

class PhaseFiltersContext {
    constructor() {
        this._outcomeOptions = getPhaseOutcomeOptions();
        this._names = new Map();
        this._tags = new Map();
        this._fingerprints = new Map();
        makeObservable(this);
    }

    get outcomeOptions() {
        return this._outcomeOptions
    }

    filterTestPhases(testId: string, phases: IPhaseFilter[], ignoreFingerprints?: boolean) {
        const outcomes = this.getFilteredOutcomes();
        const names = this.getFilteredNames(testId);
        const tags = this.getFilteredTags(testId);
        const fingerprints = ignoreFingerprints ? undefined : this.getFilteredFingerprints(testId);
        return phases.filter(phase => phase.isMatch(names, outcomes, tags, fingerprints));
    }

    getFilteredOutcomes() {
        const outcome: Set<TestPhaseOutcome> = new Set();
        this._outcomeOptions.filter(option => option.checked).forEach(option => {
            switch(option.key) {
                case TestPhaseOutcome.Interrupted:
                    outcome.add(TestPhaseOutcome.NotRun);
                    outcome.add(TestPhaseOutcome.Unknown);
                    outcome.add(TestPhaseOutcome.Interrupted);
                    break;
                case TestPhaseOutcome.Skipped:
                    outcome.add(TestPhaseOutcome.Skipped);
                    break;
                case TestPhaseOutcome.Failed:
                    outcome.add(TestPhaseOutcome.Failed);
                    outcome.add(TestPhaseOutcome.Interrupted);
                    break;
                case TestPhaseOutcome.Warning:
                    outcome.add(TestPhaseOutcome.Warning);
                    break;
                case TestPhaseOutcome.Success:
                    outcome.add(TestPhaseOutcome.Success);
                    break;
            }
        });
        return outcome;
    }

    getFilteredNames(testId: string) {
        return this._names.get(testId) ?? [];
    }

    // Sets names and #tags, leaves fingerprints untouched
    setFilteredNames(testId: string, names: string[]) {
        const filteredNames = names.filter(i => !i.startsWith("#") && !i.startsWith("!"));
        this._names.set(testId, filteredNames.map(n => n.toLowerCase()));
        this.setFilteredTags(testId, names.filter(i => i.startsWith("#")).map(i => i.substring(1).toLowerCase()));
    }

    // Sets names, #tags and !fingerprints from a single list of filter items
    setFilters(testId: string, items: string[]) {
        this.setFilteredNames(testId, items);
        this.setFilteredFingerprints(testId, items.filter(i => i.startsWith("!")).map(i => i.substring(1)));
    }

    getFilteredTags(testId: string) {
        return this._tags.get(testId);
    }

    setFilteredTags(testId: string, tags: string[]) {
        if (tags.length === 0) {
            this._tags.delete(testId);
        } else {
            this._tags.set(testId, tags);
        }
    }

    getFilteredFingerprints(testId: string) {
        return this._fingerprints.get(testId);
    }

    setFilteredFingerprints(testId: string, fingerprints: string[]) {
        if (fingerprints.length === 0) {
            this._fingerprints.delete(testId);
        } else {
            this._fingerprints.set(testId, fingerprints);
        }
    }

    @action forceRefresh() { this._refreshed++ }
    get refresh() { return this._refreshed }

    private _outcomeOptions: ICheckListOption[];
    private _names: Map<string, string[]>;
    private _tags: Map<string, string[]>;
    private _fingerprints: Map<string, string[]>;
    @observable private _refreshed: number = 0;
}
export const phaseFiltersContext = new PhaseFiltersContext();

export const CheckListOption: React.FC<{options: ICheckListOption[], onChange: (items: ICheckListOption[]) => void}> = ({options, onChange}) => {
    const [items, setItems] = useState<ICheckListOption[]>([]);
    const [update, setUpdate] = useState<number>(0);

    useEffect(() => {
        const initItems: ICheckListOption[] = [{
            key: 'SelectAll',
            text: 'Select All',
            checked: !options.some(i => !i.checked)
        }];
        
        initItems.push(...options);

        setItems(initItems);
        setUpdate(1);
    }, [options]);

    const isFiltering : boolean = useMemo(() => items.slice(1).some(i => !i.checked), [items, update]);

    if (!items.length && !update) return;

    const fitlerOptions: IContextualMenuProps = {
        items: items,
        onRenderMenuList: (props: IContextualMenuListProps) =>
                <Stack tokens={{childrenGap: 6}} style={{margin: '3px 2px'}}>
                    {props.items.map(item => <Checkbox
                                                key={item.key}
                                                label={item.text}
                                                checked={item.checked}
                                                indeterminate={item.key === 'SelectAll' && !item.checked && props.items.slice(1).some(i => i.checked)}
                                                onChange={
                                                    (ev, checked) => {
                                                        item.checked = checked;
                                                        if (item.key === 'SelectAll') {
                                                            props.items.forEach(i => i.checked = checked);
                                                        } else {
                                                            props.items[0].checked = !props.items.slice(1).some(i => !i.checked);
                                                        }
                                                        setUpdate(update + 1);
                                                        onChange(items.slice(1));
                                                    }
                                                }
                                                onRenderLabel={(props) => {
                                                    return <Stack horizontal verticalAlign="center">
                                                                <Stack style={{ paddingRight: 5 }}>
                                                                    <FontIcon style={{ fontSize: 12, color: item.color }} iconName={!!item.color? "Square" : "MultiSelect"} />
                                                                </Stack>
                                                                <Text>{props?.label?.substring(0, 16)}{props?.label && props.label.length > 16 && '...'}</Text>
                                                            </Stack>
                                                }}
                                            />)}
                </Stack>
    }

    const iconName : string = isFiltering? "ReportWarning" : "PageListFilter";
    const iconColor : string = isFiltering? styles.highlightFilter.backgroundColor : "";

    return  <IconButton
                iconProps={{iconName: iconName}}
                menuProps={fitlerOptions}
                style={{
                    fontSize:16, height: 28,
                    border: '1px solid', borderColor: dashboard.darktheme ? "#4D4C4B" : "#6D6C6B", borderRadius: 4,
                    backgroundColor: dashboard.darktheme ? "rgba(255, 255, 255, 0.1)" : "",
                    color: dashboard.darktheme ? 'white' : 'grey'
                }}
                styles={{icon: {color: iconColor}}}
            />
}

export const CheckListOptionSmall: React.FC<{options: ICheckListOption[], onChange: (items: ICheckListOption[]) => void, onDismissed?: () => void}> = ({options, onChange, onDismissed}) => {
    const [update, setUpdate] = useState<number>(0);

    const isFiltering : boolean = useMemo(() => options.filter(i => i.itemType !== ContextualMenuItemType.Header).some(i => i.checked), [options, update]);

    const fitlerOptions: IContextualMenuProps = {
        items: options,
        onMenuDismissed: onDismissed,
        onRenderMenuList: (props: IContextualMenuListProps) =>
                <Stack tokens={{childrenGap: 6}} style={{margin: '3px 2px'}}>
                    <DefaultButton
                        iconProps={{ iconName: "MultiSelect" }}
                        text="Clear All"
                        disabled={!isFiltering}
                        onClick={() => {
                            options.forEach(i => i.checked = false);
                            setUpdate(update + 1);
                            onChange(options);
                        }}
                        style={{ fontSize: 12, borderRadius: 6, height: 22, width: 120, paddingLeft: 5 }}
                    />
                    {props.items.map(item => {
                        return (item.itemType === ContextualMenuItemType.Header ?
                                    <Text key={item.key} style={{color: styles.highlightFilter.backgroundColor}}>{item.text}</Text>
                                    : <Checkbox
                                        key={item.key}
                                        label={item.text}
                                        checked={item.checked}
                                        onChange={
                                            (ev, checked) => {
                                                item.checked = checked;
                                                setUpdate(update + 1);
                                                onChange(options);
                                            }
                                        }
                                        onRenderLabel={(props) => {
                                            return <Stack verticalAlign="center" tokens={{childrenGap: 2}} style={{background: item.color ? `${item.color}60` : undefined}}>
                                                        <Text style={{padding: '0 4px'}}>{props?.label?.substring(0, 16)}{props?.label && props.label.length > 16 && '...'}</Text>
                                                        <Stack style={{ height: 3, backgroundColor: item.color }}></Stack>
                                                    </Stack>
                                        }}
                                    />)
                        }
                    )}
                </Stack>
    }

    const iconName : string = isFiltering? "Filter" : "FilterSettings";
    const iconColor : string = isFiltering? styles.highlightFilter.backgroundColor : "";

    return  <IconButton
                iconProps={{iconName: iconName}}
                menuProps={fitlerOptions}
                style={{
                    fontSize:16, height: 28,
                    border: '1px solid', borderColor: dashboard.darktheme ? "#4D4C4B" : "#6D6C6B", borderRadius: 4,
                    backgroundColor: dashboard.darktheme ? "rgba(255, 255, 255, 0.1)" : "",
                    color: dashboard.darktheme ? 'white' : 'grey'
                }}
                styles={{icon: {color: iconColor}}}
            />
}

type ArtifactHref = {
    name: string;
    reference: string;
    href: string;
}

export const PhaseArtifactsModal: React.FC<{ phase: TestPhaseStatus, artifactPaths: string[], onClose?: () => void }> = ({ phase, artifactPaths, onClose }) => {
    const [selectVer, setSelectVer] = useState(0);
    const [items, setItems] = useState<ArtifactHref[]>([]);

    useEffect(() => {
        if (artifactPaths.length === 0) return;
        const hrefs: (Promise<string> | undefined)[] = [];
        for (const artifact of artifactPaths) {
            hrefs.push(phase.artifacts?.getLink(artifact));
        }
        // get common prefix end position
        let pos = 0;
        const sortedPaths = artifactPaths.concat().sort();
        const shortest = sortedPaths[0];
        const longest = sortedPaths[sortedPaths.length - 1];
        if (shortest === longest) {
            pos = shortest.lastIndexOf('/') + 1;
        } else {
            while (pos < shortest.length && shortest.charAt(pos) === longest.charAt(pos) ) pos++;
            pos = shortest.lastIndexOf('/', pos) + 1;
        }
        
        Promise.all(hrefs).then(results => {
            const items: ArtifactHref[] = [];
            artifactPaths.forEach((artifact, index) => {
                const result = results[index];
                if (!result) return;
                items.push({name: artifact.substring(pos), reference: artifact, href: result});
            });
            setItems(items);
        });
    }, [phase, artifactPaths]);

    const { hordeClasses } = getHordeStyling();
    const styles = getStyles();

    const selector = useMemo(() => new Selection({onSelectionChanged: () => setSelectVer(Math.random)}), [phase, artifactPaths]);

    const downloadText = useMemo(() => {
        let text = "Download";
        const count = selector.getSelectedCount() || artifactPaths.length;
        if (count === 1) {
            text += ` (1 file)`;
        } else if (count > 1) {
            text += ` (${count} files)`;
        }
        return text;
    }, [selectVer]);

    const downloadZip = useCallback(() => {
        if (artifactPaths.length === 0) return;

        let items = selector.getSelection() as ArtifactHref[];
        if (items.length === 0) items = selector.getItems() as ArtifactHref[];

        // download a single file
        if (items.length === 1) {
            phase.artifacts?.download(items[0].reference);
            return;
        }

        phase.artifacts?.downloadZip(items.map(item => item.reference));

    }, [phase, artifactPaths]);

    const columns: IColumn[] = useMemo(() => [
        { key: 'column1', name: 'Name', minWidth: 794 - 32, maxWidth: 794 - 32, isResizable: false, isPadded: false },
        { key: 'column2', name: 'View_Download', minWidth: 64 + 32, maxWidth: 64 + 32, isResizable: false, isPadded: false }
    ], []);

    const renderItem = useCallback((item: ArtifactHref, index?: number, column?: IColumn) => {
        if (!column)  return null;

        if (column.name === "View_Download") {

            const href = item.href;

            return <Stack data-selection-disabled verticalAlign="center" verticalFill horizontal horizontalAlign="end" style={{ paddingTop: 0, paddingBottom: 0 }}>
                        <IconButton id="artifactview" href={`${href}&inline=true`} target="_blank" style={{ paddingTop: 1, color: "#106EBE" }} iconProps={{ iconName: "Eye", styles: { root: { fontSize: "14px" } } }} />
                        <IconButton id="artifactview" href={href} target="_blank" style={{ paddingTop: 1, color: "#106EBE" }} iconProps={{ iconName: "CloudDownload", styles: { root: { fontSize: "14px" } } }} />
                    </Stack>
        }

        if (column.name === "Name") {

            const path = (item.name as string).split("/");
            const start_index = path.length > 5? path.length - 5 : 0;

            const pathElements = path.slice(start_index).map((t, index) => {
                const last = (index + start_index) === (path.length - 1);
                let color = last ? (dashboard.darktheme ? "#FFFFFF" : "#605E5C") : undefined;
                const font = last ? undefined : "Horde Open Sans Light";
                const sep = last ? undefined : "/"
                return <Text key={`p-${index}`} styles={{ root: { fontFamily: font } }} style={{ color: color }}>{t}{sep}</Text>
            });
            if (start_index !== 0) pathElements.splice(0, 0, <Text key={`p-${item.name}`} >... /</Text>);

            return <Stack verticalFill verticalAlign="center" style={{ cursor: "pointer" }}>
                        <Stack horizontal tokens={{ childrenGap: 8 }} title={item.name}>
                            <Stack>
                                <FontIcon style={{ paddingTop: 1, fontSize: 16 }} iconName="Document" />
                            </Stack>
                            <Stack horizontal>
                                {pathElements}
                            </Stack>
                        </Stack>
                    </Stack>
        }

        return null;
    }, []);

    return <Stack>
            <Modal isOpen={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 1180, height: 820, hasBeenOpened: false, top: "80px", position: "absolute" } }} onDismiss={onClose} className={hordeClasses.modal}>
                <Stack className="horde-no-darktheme" styles={{ root: { paddingTop: 10, paddingRight: 12 } }}>
                    <Stack style={{ paddingLeft: 24, paddingRight: 24 }}>
                        <Stack tokens={{ childrenGap: 12 }} style={{ height: 800 }}>
                            <Stack horizontal verticalAlign="start">
                                <Stack style={{ paddingTop: 3 }}>
                                    <Text variant="mediumPlus" styles={{ root: { fontFamily: "Horde Open Sans SemiBold" } }}>Artifacts</Text>
                                </Stack>
                                <Stack grow />
                                <Stack horizontalAlign="end">
                                    <IconButton
                                        iconProps={{ iconName: 'Cancel' }}
                                        onClick={onClose}
                                    />
                                </Stack>
                            </Stack>
                            <Stack styles={{ root: { paddingLeft: 4, paddingRight: 0, paddingTop: 8, paddingBottom: 4 } }}>
                                <Stack tokens={{ childrenGap: 12 }}>
                                    <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 18 }} style={{ paddingBottom: 12 }}>
                                        <Text style={{fontSize: 13, fontWeight: 600, whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis', cursor: "text"}}>{phase.name}</Text>
                                        <Stack grow />
                                        <PrimaryButton text={downloadText} onClick={downloadZip}/>
                                    </Stack >
                                    <Stack style={{ height: 492 + 160, position: "relative" }}>
                                        <ScrollablePane style={{ height: 492 + 160 }}>
                                            <SelectionZone selection={selector}>
                                                <DetailsList
                                                    styles={{ root: { overflowX: "hidden" } }}
                                                    className={styles.list}
                                                    isHeaderVisible={false}
                                                    compact={true}
                                                    items={items}
                                                    columns={columns}
                                                    layoutMode={DetailsListLayoutMode.fixedColumns}
                                                    selectionMode={SelectionMode.multiple}
                                                    enableUpdateAnimations={false}
                                                    selection={selector}
                                                    selectionPreservedOnEmptyClick={true}
                                                    onShouldVirtualize={() => false}
                                                    onItemInvoked={(item: ArtifactHref) => {
                                                        window.open(`${item.href}&inline=true`, "_blank");
                                                    }}
                                                    onRenderItemColumn={renderItem}
                                                />
                                            </SelectionZone>
                                        </ScrollablePane>
                                    </Stack>
                                </Stack >
                            </Stack>
                        </Stack>
                    </Stack>
                </Stack>
            </Modal>
        </Stack>
}

export class DomainNameColors {    
    setDomain(Names: string[]) {
        // Only reset the colors if the requested name array is different than what we've already got
        if ((Names.length > 0) && (JSON.stringify(this._colorWheel.domain()) !== JSON.stringify(Names))) {
            this._colorWheel.domain(Array.from(Names));
        }
    }
    
    getDomain() {
        return this._colorWheel.domain();
    }

    get(name?: string, opacity?: string) {
        if (!name) return;
        return this._colorWheel(name) as string + (opacity ? opacity : "");
    }

    private _colorRange = dashboard.darktheme ? [...d3.schemeDark2, ...d3.schemeCategory10] : [...d3.schemeSet2,...d3.schemeTableau10];
    private _colorWheel = d3.scaleOrdinal().range(this._colorRange);
}

class TagColors {
    
    setTagColors(tagNames: string[]) {
        // Strip off the leading "#" tag indicator if it's present
        const cleanTagNames = tagNames.map(t => t.startsWith("#") ? t.substring(1) : t);

        // Only reset the colors if the requested tag array is different than what we've already got
        if ((tagNames.length > 0) && (JSON.stringify(this._tagColors.domain()) !== JSON.stringify(cleanTagNames))) {
            this._tagColors.domain(Array.from(cleanTagNames));
        }
    }

    getTagColor(tag: string) {
        // Strip off the leading "#" tag indicator if it's present
        if (tag.startsWith("#")) {
            tag = tag.substring(1);
        }
        return this._tagColors(tag) as string;
    }

    private _tagColorRange = dashboard.darktheme ? [...d3.schemeDark2, ...d3.schemeCategory10] : [...d3.schemeSet2,...d3.schemeTableau10];
    private _tagColors = d3.scaleOrdinal().range(this._tagColorRange);
}
export const tagColors = new TagColors();

export const getTestUniqueMetaIdentifiers = (testMeta: Map<string, [TestNameRef, MetadataRef[]][]>): Map<string, string[]> => {
    // Convoluted way to get unique meta identifier for each test with the same name
    return new Map(testMeta.entries().filter(([, testRefs]) => testRefs.length > 1).map(([testName, testRefs]) => {
        const testCommonKeys: string[][] = testRefs.map(([, metaRefs]) => MetadataRef.identifyCommonKeys(metaRefs));
        const commonKeys: string[] = MetadataRef.identifyCommonKeys(testRefs.map(([, metaRefs]) => metaRefs).flat());
        const uniqueKeys = testCommonKeys.reduce(
            (current, testCommonKey) => current.filter((key) => testCommonKey.filter(k => !commonKeys.includes(k)).includes(key)),
            testCommonKeys.shift() ?? []
        );
        return [testName, uniqueKeys];
    }));
}

// what sets same-name tests apart, from the metadata each one ran under
export class SameNameMetaMask {
    private readonly byName: Map<string, [TestNameRef, MetadataRef[]][]> = new Map();
    private keys?: Map<string, string[]>;

    // the metadata list may fill in after the call
    add(test: TestNameRef, metaRefs: MetadataRef[]) {
        (this.byName.get(test.name) ?? this.byName.set(test.name, []).get(test.name)!).push([test, metaRefs]);
        this.keys = undefined;
    }

    // keys whose values differ among same-name tests, undefined for a unique name
    keysOf(test: TestNameRef): string[] | undefined {
        this.keys ??= getTestUniqueMetaIdentifiers(this.byName);
        return this.keys.get(test.name);
    }

    // joined values of those keys, undefined when there are none
    describe(test: TestNameRef, meta?: MetadataRef): string | undefined {
        const values = meta?.getCommonValues(this.keysOf(test));
        return values?.length ? values.join(" / ") : undefined;
    }
}

export const StreamSelector: React.FC<{ streams: string[], onClick: (stream: string) => void, selected?: string, edited?: string[] }> = memo(({ streams, onClick, selected, edited }) => {
    const menuProps: IContextualMenuProps = getStreamOptions(streams, onClick, selected, NO_OTHER_STREAM_TEXT, edited);
    return <DefaultButton
                style={{ height: 24, fontSize: 11, whiteSpace: 'nowrap', borderWidth: 0, borderRadius: 6, backgroundColor: styles.streamBadge.backgroundColor }}
                menuProps={menuProps}
                text={selected? projectStore.streamById(selected)?.fullname ?? selected : "Compare stream"}
            />
});

export const EditableTextField: React.FC<{ label?: string, onChange: (value: string | undefined) => void, text?: string, placeholder?: string, multiline?: boolean, style?: any, loaded?: boolean, disableMarkdown?: boolean, onEditingChange?: (editing: boolean) => void }> = ({ label, text, onChange, placeholder, multiline, style, loaded, disableMarkdown, onEditingChange }) => {

    const [enableEditing, setEnableEditing] = useState<boolean>(false);
    // only report real transitions, the field closes two ways
    const editingRef = useRef<boolean>(false);

    const setEditing = (value: boolean) => {
        if (editingRef.current === value) return;
        editingRef.current = value;
        setEnableEditing(value);
        onEditingChange?.(value);
    };

    const styles = getStyles();
    const textHasMultilines = useMemo(() => (text??"").indexOf('\n') > 0, [text]);

    return <Stack className={styles.editable} horizontal tokens={{childrenGap: 6}} style={style} grow>
                <Stack horizontal tokens={{childrenGap: 6}} grow verticalAlign="start" style={{overflow: 'hidden'}}>
                    {!!label && <Label>{label}: </Label>}
                    {!enableEditing &&
                        <Stack style={{cursor: 'text', padding: 5, overflow: 'hidden'}} grow verticalFill
                            onClick={() => {setEditing(true)}}
                        >
                            {!!text &&
                                <>
                                    {!disableMarkdown && <Markdown styles={{ subComponentStyles: { paragraph: { root: { marginTop: 0 } } } }}>{text}</Markdown>}
                                    {disableMarkdown && <Text style={{overflow: 'hidden', textOverflow: 'ellipsis'}}>{text}</Text>}
                                </>
                            }
                            {!text && <Text className={styles.placeholder}>{placeholder}</Text>}
                        </Stack>}
                    {enableEditing &&
                        <TextField
                            key={`text-${loaded}`}
                            defaultValue={text}
                            onNotifyValidationResult={(_, value) => {
                                if (!editingRef.current) return;
                                if (!value) { value = undefined; }
                                if (value !== text) { onChange(value); }
                                setEditing(false);
                            }}
                            onKeyDown={(ev) => {
                                if (ev.key !== "Escape") return;
                                ev.preventDefault();
                                ev.stopPropagation();
                                setEditing(false);
                            }}
                            validateOnFocusOut
                            validateOnLoad={false}
                            multiline={multiline || textHasMultilines}
                            borderless
                            autoAdjustHeight
                            styles={{root: {width: '100%'}}}
                            placeholder={placeholder}
                            autoFocus
                        />
                    }
                </Stack>
                <Stack className="Edit" style={{padding: 2, minHeight: multiline? 50 : undefined}} verticalFill verticalAlign="center" onClick={() => {setEditing(!enableEditing);}}>
                    <FontIcon style={{ fontSize: 12 }} iconName="Edit" />
                </Stack>
            </Stack>    
}

// validate returns why a user can't be picked, the modal stays open with it
export const UserPickerModal: React.FC<{ defaultUser?: GetUserResponse, onSelect: (userId?: string) => void, onClose: () => void, validate?: (userId: string) => string | undefined }> = ({ defaultUser, onSelect, onClose, validate }) => {

    const [state, setState] = useState<{ error?: string, userId?: string }>({});

    const { hordeClasses } = getHordeStyling();

    const onValidate = async () => {
        const userId = state.userId;

        if (userId && userId === defaultUser?.id) {
            state.error = `Already selected this user`;
            setState({ ...state });
            return;
        }

        const refused = userId ? validate?.(userId) : undefined;
        if (refused) {
            setState({ ...state, error: refused });
            return;
        }

        onSelect(userId);
        onClose();
    }

    return <Modal isOpen={true} className={hordeClasses.modal} styles={{ main: { padding: 8, width: 540 } }} onDismiss={() => { onClose() }}>
            <Stack horizontal styles={{ root: { padding: 8 } }}>
                <Stack.Item grow={2}>
                    <Text variant="mediumPlus">Select a user</Text>
                </Stack.Item>
                <Stack.Item grow={0}>
                    <IconButton
                        iconProps={{ iconName: 'Cancel' }}
                        ariaLabel="Close popup modal"
                        onClick={() => { onClose(); }}
                    />
                </Stack.Item>
            </Stack>

            {!!state.error && <MessageBar
                messageBarType={MessageBarType.error}
                isMultiline={false}> {state.error} </MessageBar>}

            <Stack styles={{ root: { padding: 8 } }}>
                <Stack grow>
                    <Stack tokens={{ childrenGap: 4 }}>
                    <UserSelect autoFocus handleSelection={(id => {
                        setState({ userId: id })
                    })} userIdHints={defaultUser? [defaultUser.id] : undefined} defaultUser={defaultUser} noResultsFoundText="No users found" />
                    {!validate && <Text variant="small" style={{ paddingTop: 4 }}>Leave blank to unassign</Text>}
                    </Stack>
                </Stack>
                
                <Stack horizontal tokens={{ childrenGap: 16 }} styles={{ root: { paddingTop: 24, paddingLeft: 8, paddingBottom: 8 } }}>
                    <Stack grow />
                    <PrimaryButton text="Select" disabled={!!validate && !state.userId} onClick={() => { onValidate(); }} />
                    <DefaultButton text="Cancel" onClick={() => { onClose(); }} />
                </Stack>
            </Stack>
        </Modal>;
};

export const SessionListSelector = (items: TestSessionResult[] | PhaseSessionResult[], index: number, text?: string): JSX.Element => {
    const selectedFilter = dashboard.darktheme ? "brightness(1.5)" : "brightness(0.5)";
    const backColor = dashboard.darktheme ? "#2D2B29" : "#EDEBE9";
    const textColor = dashboard.darktheme ? "#979797ff" : "#707070ff";

    return <Stack>
                <Stack style={{height: 3, backgroundColor: backColor}} grow horizontal tokens={{childrenGap: items.length < 20? 1: 0}}>
                    { items.map( (item, i) => {
                            const itemFilter = index === i? selectedFilter : undefined;
                            return <Stack key={`s-${i}`} grow verticalFill style={{backgroundColor: getSessionColor(item), filter: itemFilter}}></Stack>
                        } )
                    }
                </Stack>
                {!!text && <Text style={{color: textColor}} variant="xSmall">&ensp;{text}</Text>}
            </Stack>
}

export class CircularList<T> {
    constructor(items: T[]) {
        this._items = items;
        this._cursor = -1;
    }

    setCursor(item: T | undefined): number {
        if (item === undefined) {
            this._cursor = -1;
        } else if (this.selected !== item) {
            this._cursor = this._items.findIndex(i => i === item);
        }

        return this._cursor;
    }

    get selected(): T | undefined {
        if (this._cursor === -1) return;
        return this._items[this._cursor];
    }

    next(): T {
        if (++this._cursor === this._items.length) this._cursor = 0;
        return this._items[this._cursor];
    }

    back(): T {
        if (--this._cursor < 0) this._cursor = this._items.length - 1;
        return this._items[this._cursor];
    }

    get cursor() {
        return this._cursor;
    }

    get length() {
        return this._items.length;
    }

    private _cursor: number;
    private _items: T[];
}
