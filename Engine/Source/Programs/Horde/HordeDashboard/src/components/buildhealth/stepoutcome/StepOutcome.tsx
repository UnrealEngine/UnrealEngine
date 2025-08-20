// Copyright Epic Games, Inc. All Rights Reserved.

import { Stack, DetailsList, IColumn, mergeStyleSets, SelectionMode, TooltipHost, DetailsListLayoutMode, ConstrainMode, Dialog, DialogType, Label, IGroup, ScrollablePane, Spinner, SpinnerSize } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import { getHordeStyling } from 'horde/styles/Styles';
import React, { useEffect, useRef, useState } from 'react';
import { Text } from '@fluentui/react/lib/Text';
import { encodeStepNameFromStepNameHeader, StepNameHeader, StepOutcomeTable, StepOutcomeTableEntry } from "./StepOutcomeDataTypes";
import { StepOutcomeFilters, StepOutcomeDataHandler } from "./StepOutcomeDataHandler";
import dashboard, { StatusColor } from "horde/backend/Dashboard";

// #region -- UI Helper Methods --

const ROW_HEADER_NAME: string = "stepName" as const;

/**
 * Produces Fluent UI compatible groups from the provided Step Outcome Table. Groups are currently derived based on Streams.
 * @param stepOutcomeTable The step outcome table to use in producing Fluent UI groups.
 * @returns The Fluent UI compatible groups.
 */
function getFluentGroups(stepOutcomeTable: StepOutcomeTable): any[] {
    let returnGroups: IGroup[] = [];
    let startIdx = 0;

    for (const [key, value] of stepOutcomeTable.tableStreamMetadata) {
        let streamGroup: IGroup = {
            key: key,
            name: key,
            count: value,
            startIndex: startIdx,
            isCollapsed: false
        };
        startIdx += value;
        returnGroups.push(streamGroup);
    }
    return returnGroups;
}


/**
 * Produces Fluent UI compatible columns from the provided Step Outcome Table.
 * @param stepOutcomeTable The step outcome table to use in producing Fluent UI columns.
 * @returns The Fluent UI compatible columns.
 */
function getFluentColumns(stepOutcomeTable: StepOutcomeTable): IColumn[] {
    const columns: IColumn[] = [
        {
            key: ROW_HEADER_NAME,
            name: '',
            fieldName: ROW_HEADER_NAME,
            minWidth: 300,
            onRender: (item) => {
                return (
                    <TooltipHost content={
                        <div>
                            <Stack>
                                <Label>Step:</Label>
                                <Text style={{ paddingLeft: 8 }}>
                                    {item.stepName.stepName}
                                </Text>
                            </Stack>
                            <Stack>
                                <Label>Stream:</Label>
                                <Text style={{ paddingLeft: 8 }}>
                                    {item.stepName.streamId}
                                </Text>
                            </Stack>
                        </div>
                    }>
                        <div style={{ whiteSpace: 'normal', wordWrap: 'break-word', minHeight: 20, maxHeight: 20 }}>
                            {` ${item.stepName.stepName}`}
                        </div>
                    </TooltipHost>
                );
            },
        }
    ];

    // We want to inject dates into the DetailsList column headers in order to assist with data consumption.
    // Keep accumulators for the corresponding date strings.
    let prevDay: string | null = null;
    let prevChangelist: string | null = null;

    for (let i: number = 0; i < stepOutcomeTable.changeColHeaders.length; ++i) {

        // If the date associated with the changelist header has changed since the last, we are on a new day. Set that as the colimn.
        let changeHeader = stepOutcomeTable.changeColHeaders[i];
        if (changeHeader.date !== undefined) {
            const headerDate = new Date(changeHeader.date!);
            const headerChangelist = changeHeader.change.toString();

            // Extract the day portion as YYYY-MM-DD
            const dayStr = `${headerDate.getUTCFullYear()}-${headerDate.getUTCMonth() + 1}-${headerDate.getUTCDate()}`;

            if (prevDay !== dayStr) {
                prevDay = dayStr;
                prevChangelist = headerChangelist;
                columns.push({
                    key: `${prevDay}_${changeHeader.change}`,
                    name: changeHeader.change.toString(),
                    minWidth: 10,

                    onRenderHeader: (props, defaultRender) => {
                        if (!props || !defaultRender) return null;

                        return (
                            <div className={headerStylesHighlight.headerCell}>
                                <TooltipHost>
                                    {dayStr}
                                </TooltipHost>
                            </div>
                        );
                    }
                });
            }
        }

        // Push all columns that relate to changelists.
        columns.push({
            key: changeHeader.change.toString(),
            name: changeHeader.change.toString(),
            fieldName: changeHeader.change.toString(),
            minWidth: 10,
            onRenderHeader: (props, defaultRender) => {
                if (!props) {
                    return null;
                }
                let innerChange = stepOutcomeTable.changeColHeaders[props?.columnIndex];
                return props && defaultRender ? (
                    <TooltipHost content={
                        <Stack>
                            <Label>Change:  </Label>
                            <Text style={{ paddingLeft: 8 }}>{changeHeader.change}</Text>
                            <Label>Date (UTC): </Label>
                            <Text style={{ paddingLeft: 8 }} >{new Date(changeHeader.date!).toISOString()}</Text>
                            <Label>Date (Local): </Label>
                            <Text style={{ paddingLeft: 8 }} >{new Date(changeHeader.date!).toString()}</Text>
                        </Stack>
                    }
                    >
                        {defaultRender(props)}
                    </TooltipHost>
                ) : null
            },
            onRender: (item: any) => {
                const entry = item[changeHeader.change.toString()] as StepOutcomeTableEntry | null;
                let bgColor = 'transparent';

                if (entry) {
                    let retrievedCellStype = getCellStyle(entry);
                    bgColor = retrievedCellStype.bgColor;
                }

                return (
                    <TooltipHost content={
                        <Stack>
                            <Label>Change:</Label>
                            <Text style={{ paddingLeft: 8 }}>{changeHeader.change}</Text>
                            {entry && (
                                <>
                                    <Label>Stream:</Label>
                                    <Text style={{ paddingLeft: 8 }}>{entry.streamId}</Text>
                                    <Label>Job:</Label>
                                    <Text style={{ paddingLeft: 8 }}>{entry.jobName}</Text>
                                    <Label>Step:</Label>
                                    <Text style={{ paddingLeft: 8 }}>{entry.stepResponse.name}</Text>
                                </>)}
                        </Stack>
                    }>
                        <div
                            style={{
                                backgroundColor: bgColor,
                                minHeight: 20, maxHeight: 20,
                                minWidth: 20, maxWidth: 20,
                            }}
                        >
                            &nbsp;
                        </div>
                    </ TooltipHost>

                );
            }
        });
    }

    return columns;
}

/**
 * Produces Fluent UI compatible rows from the provided Step Outcome Table.
 * @param stepOutcomeTable The step outcome table to use in producing Fluent UI rows.
 * @returns The Fluent UI compatible rows.
 */
function getFluentRows(stepOutcomeTable: StepOutcomeTable): StepOutcomeFluentRow[] {
    let items: StepOutcomeFluentRow[] = [];

    for (let i: number = 0; i < stepOutcomeTable.stepNameRowHeaders.length; ++i) {
        let rows: StepOutcomeTableEntry[] = [...handler.StepOutcomeTableData.getStepOutputRow(encodeStepNameFromStepNameHeader(stepOutcomeTable.stepNameRowHeaders[i]))];
        let fluentRowEntry: StepOutcomeFluentRow = { [ROW_HEADER_NAME]: stepOutcomeTable.stepNameRowHeaders[i] };
        for (let y: number = 0; y < rows.length; ++y) {
            let tableEntry: StepOutcomeTableEntry = rows[y];
            if (tableEntry.change === undefined) {
                continue;
            }
            fluentRowEntry[tableEntry.change!.toString()] = tableEntry;
        }
        items.push(fluentRowEntry);
    }

    return items;
}

// #endregion -- UI Helper Methods --

// #region -- View Components --

type StepOutcomeFluentRow = {
    [ROW_HEADER_NAME]: StepNameHeader;
    [change: string]: StepOutcomeTableEntry | StepNameHeader | string | undefined;
};

type StepOutcomeTableProps = {
    filters: StepOutcomeFilters;
    handler: StepOutcomeDataHandler;
    onCellSelected: (item: StepOutcomeTableEntry) => void;
};

interface StepOutcomeViewProps {
    filter: StepOutcomeFilters;
    refreshTime?: number;
}

// #region -- Styles  --

/**
 * Defines the style for column headers.
 */

const stepOutcomeModalClasses = mergeStyleSets(
    {
        issueModalDividers: {
            borderBottom: `1px solid rgba(80, 80, 80, 1)`
        }
    }
);

const headerStylesHighlight = mergeStyleSets({
    headerCell: {
        fontWeight: '700 !important',
        fontSize: 'larger !important'
    },
});

const stepOutcomeTableClasses = mergeStyleSets({
    stepOutcomeTableHeaders: {
        selectors: {
            '.ms-DetailsHeader-cellName': {
                fontWeight: 200
            },
            '.ms-DetailsList-headerWrapper': {
                position: 'sticky'
            },
            '.ms-DetailsHeader-cellTitle': {
                writingMode: 'vertical-lr',
                transform: 'rotate(180deg)',
                whiteSpace: 'nowrap',
                textAlign: 'center',
                paddingBottom: '10px',
                width: '36px !important',
                userSelect: 'text',
            },
            '.ms-DetailsHeader': {
                minHeight: '100px',
                lineHeight: 'normal',
                paddingTop: '0 !important',
            },
            '.ms-DetailsHeader-cell': {
                verticalAlign: 'bottom',
                minHeight: '80px',
                borderLeft: '1px solid rgba(41, 41, 41, 0.35)', borderRight: '1px solid  rgba(41, 41, 41, 0.35)'
            },
            '.ms-DetailsHeader-cell span': {
                overflow: 'visible',
            },
            '.ms-List-cell': {
                minHeight: 40,
                height: 40,
            },
            '.ms-SelectionZone': {
                display: 'none',
            },
        },
    },
    removeCellContentPadding: {
        selectors: {
            '.ms-DetailsRow-cell': {
                paddingLeft: '0 !important',
            }
        }
    },
    hideGroupCollapseButton: {
        selectors: {
            'button.ms-GroupHeader-expand': {
                display: 'none',
            },
            '.ms-GroupHeader': {
                height: '35px'
            }
        },
    },
    hideGroupHeaderTitle: {
        selectors: {
            '.ms-GroupHeader': {
                height: '35px'
            },
            '.ms-GroupHeader-title': {
                display: 'none',
            },
            'button.ms-GroupHeader-expand': {
                display: 'none',
            },
            '.ms-GroupSpacer': {
                width: '0 !important',
            },
            '.ms-DetailsRow-cell': {
                padding: '10px 4px',
                // Cleanup work for proper squares
                // maxHeight: '35px',
                // width: '35px !important',
                // maxWdith: '35px',
                borderLeft: '1px solid  rgba(41, 41, 41, 0.35)', borderRight: '1px solid  rgba(41, 41, 41, 0.35)'
            },

        },
    },
    disableGroupCollapseButton: {
        selectors: {
            '.ms-GroupHeader-dropIcon': {
                display: 'none',
                pointerEvents: 'none',
                opacity: 0.5,
            },
        },
    },
    stickyHeaderOverride: {
        selectors: {
            '.ms-DetailsHeader-cellTitle': {
                writingMode: 'vertical-rl',
                whiteSpace: 'nowrap',
                textAlign: 'center',
                padding: '4px 2px',
                paddingBottom: '10px',
                width: '36px !important',
            },
            '.ms-DetailsHeader': {
                minHeight: '100px',
            },
        },
    },
});

// #endregion -- Styles  --


// #region -- Modal Popup View --

type StepOutcomeFocusModalProps = {
    item: StepOutcomeTableEntry;
    onDismiss?: (_ev?: React.MouseEvent<HTMLButtonElement>) => any;
};

/**
 * Normalizes an ambiguous input (Date | string) to a Date object. 
 * @param input 
 * @returns 
 */
function toDate(input?: Date | string): Date | undefined {
    if (!input) return undefined;

    if (input instanceof Date) {
        return input;
    }

    const parsed = new Date(input);
    return isNaN(parsed.getTime()) ? undefined : parsed;
}

/**
 * Generates a formatted duration provided a start and finish time.
 * @param startISO The start time, in string representation.
 * @param finishISO The finish time, in string representation.
 * @returns The formated duration.
 */
function formatDuration(startISO: string, finishISO: string): string {
    const start = new Date(startISO);
    const finish = new Date(finishISO);
    const diffMs = finish.getTime() - start.getTime();
    const diffSeconds = Math.floor(diffMs / 1000);

    const hours = Math.floor(diffSeconds / 3600);
    const minutes = Math.floor((diffSeconds % 3600) / 60);
    const seconds = diffSeconds % 60;

    return `${hours}h ${minutes}m ${seconds}s`;
}

/**
 * React Component representing the Step Outcome focus.
 */
const StepOutcomeFocusModal: React.FC<StepOutcomeFocusModalProps> = ({ item, onDismiss }) => {
    const startDate = toDate(item.stepResponse.startTime);
    const finishDate = toDate(item.stepResponse.finishTime);
    let duration: string = item.stepResponse.state === "Skipped" ? "N/A" : "Ongoing";

    const [issueRequestComplete, setIssueRequestComplete] = useState(false);

    useEffect(() => {
        if (!issueRequestComplete) {
            handler.populateStepOutcomeTableEntryIssueData(item, setIssueRequestComplete);
        }
    }, []);

    if (startDate && finishDate) {
        duration = formatDuration(startDate.toISOString(), finishDate.toISOString());
    }

    return (
        <Dialog
            modalProps={{
                isBlocking: false,
                topOffsetFixed: true,
                styles: {
                    root: {
                        selectors: {
                            ".ms-Dialog-title": {
                                paddingTop: '24px',
                                paddingLeft: '32px'
                            }
                        }
                    }
                }
            }}
            onDismiss={onDismiss}
            hidden={false}
            minWidth={1200}
            dialogContentProps={{
                type: DialogType.close,
                onDismiss: onDismiss,
                title: item.stepResponse.name,
            }}>
            <Stack>
                <Stack horizontal tokens={{ childrenGap: 16 }} styles={{ root: { width: '100%', flexGrow: 0 } }}>

                    {/* Left Column - Step Details*/}
                    <Stack styles={{ root: { width: '35%' } }} tokens={{ childrenGap: 4 }}>
                        {[
                            ['Date', startDate ? startDate.toDateString() : "N/A"],
                            ['Stream', item.streamId],
                            ['Code Change', item.change],
                            ['Job', item.jobName],
                            ['Step', item.stepResponse.name],
                            ['Duration', duration],
                            ['State', item.stepResponse.state],
                            ['Outcome', item.stepResponse.outcome],
                            ['Job Link', <a href={`/job/${item.jobId}`} target="_blank" rel="noopener noreferrer">View Job</a>],
                            ['Step Link', <a href={`/job/${item.jobId}?step=${item.stepResponse.id}`} target="_blank" rel="noopener noreferrer">View Step</a>]
                        ].map(([label, value], index) => (
                            <Stack key={`modal_step_item_${index}`} horizontal tokens={{ childrenGap: 12 }}>
                                <Label styles={{ root: { minWidth: 100, padding: 0 } }}>{label}:</Label>
                                <Text>{value}</Text>
                            </Stack>
                        ))}
                    </Stack>

                    {/* Right Column - Issues*/}
                    <div style={{ width: '65%', maxHeight: 400, overflow: 'auto', position: 'relative' }}>
                        <ScrollablePane styles={{ root: { height: '100%' } }}>
                            <Stack tokens={{ childrenGap: 8 }}>
                                <Stack horizontal tokens={{ childrenGap: 4 }} className={stepOutcomeModalClasses.issueModalDividers}>
                                    <Label styles={{ root: { padding: 0 } }}>Issue Count:</Label>
                                    <Text>{item.issuesData.length}</Text>
                                    <Text>[{item.issuesData.filter((issue) => !issue.resolvedAt).length} unresolved, {item.issuesData.filter((issue) => issue.resolvedAt).length} resolved]</Text>
                                </Stack>
                                {item.issuesData.length > 0 ?
                                    <Stack tokens={{ childrenGap: 10 }} styles={{ root: { paddingLeft: 16 } }}>
                                        {item.issuesData.map((issue, index) => (
                                            <Stack key={`modal_issue_item_${index}`} tokens={{ childrenGap: 4 }} className={stepOutcomeModalClasses.issueModalDividers}>
                                                {[
                                                    ['Issue', issue.id],
                                                    ['Issue Link', <a href={`/job/${item.jobId}?step=${item.stepResponse.id}&issue=${issue.id}`} target="_blank" rel="noopener noreferrer">View Issue</a>],
                                                    ['Issue Summary', issue.summary],
                                                    ['Status', issue.resolvedAt ? "Resolved" : "Unresolved"],
                                                    ['Resolved Streams', `[${issue.resolvedStreams.join(', ')}]`],
                                                    ['Unresolved Streams', `[${issue.unresolvedStreams.join(', ')}]`]
                                                ].map(([label, value], j) => (
                                                    <Stack key={j} horizontal tokens={{ childrenGap: 12 }}>
                                                        <Label styles={{ root: { minWidth: 150, padding: 0 } }}>{label}:</Label>
                                                        <Text>{value}</Text>
                                                    </Stack>
                                                ))}
                                            </Stack>
                                        ))}
                                    </Stack> : null
                                }
                            </Stack>
                        </ScrollablePane>
                    </div>
                </Stack>
            </Stack>
        </Dialog>
    );
};

// #endregion -- Modal Popup View --

/**
 * Gets the cell style given the provided StepOutcomeTableEntry.
 * @param entry The entry to base the style off of.
 * @returns The matching style given the state of the entry. 
 */
function getCellStyle(entry: StepOutcomeTableEntry | null): { bgColor: string } {
    const scolors = dashboard.getStatusColors();
    let resultColor: string = 'transparent';

    if (!entry) {
        return { bgColor: resultColor };
    }

    const WarningStr: string = "Warnings";
    const SuccessStr: string = "Success";
    const SkippedStr: string = "Skipped";
    const FailureStr: string = "Failure";

    const { stepResponse } = entry;
    const { outcome, state } = stepResponse;
    const colors: Record<string, string> = {
        "Success": scolors.get(StatusColor.Success)!,
        "Failure": scolors.get(StatusColor.Failure)!,
        "Warnings": scolors.get(StatusColor.Warnings)!,
        "Skipped": scolors.get(StatusColor.Skipped)!,
        "Running": scolors.get(StatusColor.Running)!,
        "Waiting": scolors.get(StatusColor.Waiting)!,
        "Ready": scolors.get(StatusColor.Ready)!,
        "Unspecified": scolors.get(StatusColor.Skipped)!,
    };

    // There are some interesting mappings going on internally with respect to state & outcome. Outcome & State have overlapping "result view" space, and as such we need to 
    // narrowly select the edge cases (e.g. outcome=success && state=completed uniquely signifies a completed run with no errors, otherwise outcome=success it could mean ready, waiting, or running).
    // Then we can fall back to the state as the truth.
    if (outcome === FailureStr) {
        resultColor = state === SkippedStr ? colors[SkippedStr] : colors[FailureStr];
    }
    // A step can be emitting warnings whilst still running, so we narrowly select this colouring.
    else if (outcome === WarningStr) {
        resultColor = colors[WarningStr];
    }
    // A step can have a completed outcome, but merely be waiting to run, running, or ready.
    else if (outcome === SuccessStr && state === "Completed") {
        resultColor = colors[SuccessStr];
    }
    // The edge cases have been satisfied, yield to the state to define result view color.
    else {
        resultColor = colors[state];
    }

    return { bgColor: resultColor };
}

/**
 * React Component that represents the provided stepOutcomeTable. This is a standard HTML table.
 * @param stepOutcomeTable The data to base the table off of.
 * @returns React Component.
 */
function GenerateClassicTable(stepOutcomeTable: StepOutcomeTable): JSX.Element {
    const { modeColors } = getHordeStyling();
    return (
        <div style={{ overflow: 'auto', maxHeight: '600px', maxWidth: '100%' }}>
            <table
                style={{
                    borderCollapse: 'separate',
                    borderSpacing: '2px',
                    width: '100%',
                    tableLayout: 'fixed', // Fix column widths strictly
                }}
            >
                <thead>
                    <tr>
                        <th
                            style={{
                                position: 'sticky',
                                top: 0,
                                left: 0,
                                zIndex: 3,
                                backgroundColor: modeColors.background,
                                maxWidth: 200,
                                minWidth: 180,
                                width: 180,
                                whiteSpace: 'nowrap',
                                overflow: 'hidden',
                                textOverflow: 'ellipsis',
                                height: '100px',
                            }}
                        >
                            Step
                        </th>
                        {stepOutcomeTable.changeColHeaders.slice(0, 20).map((col, idx) => (
                            <th
                                key={idx}
                                style={{
                                    position: 'sticky',
                                    top: 0,
                                    zIndex: 2,
                                    backgroundColor: modeColors.background,
                                    writingMode: 'vertical-rl',
                                    textAlign: 'left',
                                    whiteSpace: 'nowrap',
                                    height: '40px',
                                    width: '40px',
                                }}
                            >
                                <div
                                    style={{
                                        transform: 'rotate(180deg)',
                                        display: 'inline-block',
                                        padding: '8px 0',
                                    }}
                                >
                                    {col.change}
                                </div>
                            </th>
                        ))}
                    </tr>
                </thead>
                <tbody>
                    {stepOutcomeTable.stepNameRowHeaders.slice(0, 20).map((key, rIdx) => (
                        <tr key={rIdx} style={{ height: '40px' }}>
                            <td
                                title={key.stepName}
                                style={{
                                    position: 'sticky',
                                    left: 0,
                                    zIndex: 1,
                                    backgroundColor: modeColors.background,
                                    whiteSpace: 'nowrap',
                                    overflow: 'hidden',
                                    textOverflow: 'ellipsis',
                                    maxWidth: 200,
                                    minWidth: 180,
                                    width: 180,
                                    height: '40px',
                                }}
                            >
                                {`${key.stepName}(${key.streamId})`}
                            </td>
                            {[...stepOutcomeTable.getStepOutputRow(encodeStepNameFromStepNameHeader(key))]
                                .slice(0, 20)
                                .map((entry, cIdx) => {
                                    const { bgColor } = getCellStyle(entry);
                                    return (
                                        <td
                                            key={cIdx}
                                            style={{
                                                backgroundColor: bgColor,
                                                padding: 0,
                                                margin: 0,
                                                width: '40px',
                                                height: '40px',
                                                textAlign: 'center',
                                            }}
                                        >
                                            <div
                                                style={{
                                                    display: 'block',
                                                    width: '100%',
                                                    height: '100%',
                                                    textDecoration: 'none',
                                                }}
                                            >
                                                &nbsp;
                                            </div>
                                        </td>
                                    );
                                })}
                        </tr>
                    ))}
                </tbody>
            </table>
        </div>

    );
}

/**
 * React Component that provides refresh spinner on incremental refresh. 
 * Note: This is a separate component to prevent rerender of primary table @see GenerateFluentUITable upon refresh spinner.
 * @returns React Component.
 */
const IncrementalRefreshIndicatorPanel: React.FC<{ handler: StepOutcomeDataHandler }> = observer(({ handler }) => (
    <div
        style={{
            gridRow: '1 / span 2',
            gridColumn: 3,
            overflowY: 'auto',
            width: 25,
        }}
    >
        {handler.isInIncrementalDataRefresh && <Spinner size={SpinnerSize.small} />}
    </div>
));

/**
 * React Component that represents the provided stepOutcomeTable. This is a Fluent UI table.
 * @param stepOutcomeTable The data to base the table off of.
 * @returns React Component.
 */
function GenerateFluentUITable(stepOutcomeTable: StepOutcomeTable, onCellClick: any): JSX.Element {
    /**
     * This is a fairly "virtual" (aka hacky) table in the following respects:
     * - We need to have a sticky header, and first column
     * - Sticky component works well for header, but not at all for first column
     * - As a result, we have opted to take the following strategy:
     *      - Create a dual "panel" view:
     *          - Left panel is the 1st column; the Step Names
     *          - Right panel - Top Stack is the Headers for all the changes
     *          - Right panel - Bottom Stack is the cell data for all the steps
     *      - Synchronize the Left panel vertical scroll to the Right Panel - Bottom Stack vertical scroll
     *      - Synchronize the Rigth Panel Top Stack horizontal scroll to the Right Panel - Bottom Stack horizontal scroll
     * 
     * Whilst it's a tad hacky, it's predictable and easy to reason.
     */

    const leftPaneRef = useRef<HTMLDivElement>(null);
    const rightTopPaneRef = useRef<HTMLDivElement>(null);
    const rightBottomPaneRef = useRef<HTMLDivElement>(null);

    const isSyncingVertical = useRef(false);
    const isSyncingHorizontal = useRef(false);

    const allColumns = getFluentColumns(stepOutcomeTable);
    const items = getFluentRows(stepOutcomeTable);
    const groups = getFluentGroups(stepOutcomeTable);

    const firstColumn = allColumns.slice(0, 1);
    const restColumns = allColumns.slice(1);
    const [hasScrollbar, setHasScrollbar] = useState(false);

    useEffect(() => {
        const checkScroll = () => {
            const el = rightBottomPaneRef.current;
            if (el) setHasScrollbar(el.scrollWidth > el.clientWidth);
        };

        checkScroll();
        const resizeObserver = new ResizeObserver(checkScroll);
        rightBottomPaneRef.current && resizeObserver.observe(rightBottomPaneRef.current);
        return () => resizeObserver.disconnect();
    }, []);

    // Stash data structure to not create on all scroll events.
    const targetMap = {
        vertical: {
            left: rightBottomPaneRef,
            rightBottom: leftPaneRef,
        },
        horizontal: {
            rightTop: rightBottomPaneRef,
            rightBottom: rightTopPaneRef,
        },
    };

    const VERTICAL_SCROLL_AFFORDANCE = 8;

    const handleScroll = (direction: 'vertical' | 'horizontal', source: 'left' | 'rightTop' | 'rightBottom') => {
        const isVertical = direction === 'vertical';
        const syncRef = isVertical ? isSyncingVertical : isSyncingHorizontal;
        const targetRef = targetMap[direction][source];

        return (e: React.UIEvent<HTMLDivElement>) => {
            if (syncRef.current) return;
            syncRef.current = true;

            const el = e.currentTarget;
            let scrollValue = isVertical ? el.scrollTop : el.scrollLeft;

            // Clamp for rightTop horizontal due to how we need to overlay the top DetailList as a "sticky row header".
            if (!isVertical && source === 'rightTop') {
                const maxAllowed = el.scrollWidth - el.clientWidth - VERTICAL_SCROLL_AFFORDANCE;
                scrollValue = Math.min(scrollValue, maxAllowed);
                el.scrollLeft = scrollValue; // keep UI in sync immediately
            }

            if (targetRef?.current) {
                if (isVertical) {
                    targetRef.current.scrollTop = scrollValue;
                } else {
                    targetRef.current.scrollLeft = scrollValue;
                }
            }

            requestAnimationFrame(() => {
                syncRef.current = false;
            });
        };
    };

    const gridStyle = {
        display: 'grid',
        gridTemplateRows: 'auto 1fr',
        gridTemplateColumns: 'auto 1fr',
        maxHeight: '85vh',
        overflow: 'hidden',
    };

    return (
        <div style={gridStyle}>
            {/* Left Panel - Left Column - Step Name - (sticky) */}
            <div
                ref={leftPaneRef}
                onScroll={handleScroll('vertical', 'left')}
                className="no-scrollbar"
                style={{
                    maxHeight: '100%',
                    overflowY: 'auto',
                    position: 'relative',
                    gridRow: 2,
                    gridColumn: 1,
                    overflowX: 'scroll',
                    paddingBottom: hasScrollbar ? '17px' : '0',
                    zIndex: 1,
                    scrollbarWidth: 'none',
                    msOverflowStyle: 'none',
                }}
            >
                <DetailsList
                    items={items}
                    columns={firstColumn}
                    groups={groups}
                    selectionMode={SelectionMode.none}
                    layoutMode={DetailsListLayoutMode.fixedColumns}
                    constrainMode={ConstrainMode.unconstrained}
                    isHeaderVisible={false}
                    className={stepOutcomeTableClasses.hideGroupCollapseButton}
                />
            </div>

            {/* Right Panel - Top Stack - Change Header Row (sticky) */}
            <div
                ref={rightTopPaneRef}
                onScroll={handleScroll('horizontal', 'rightTop')}
                className="no-scrollbar"
                style={{
                    gridRow: 1,
                    gridColumn: 2,
                    overflowX: 'auto',
                    minHeight: '80px',
                    maxHeight: '400px',
                    position: 'relative',
                    zIndex: 2,
                }}
            >
                <DetailsList
                    items={[]} // header only
                    columns={restColumns}
                    isHeaderVisible={true}
                    selectionMode={SelectionMode.none}
                    className={stepOutcomeTableClasses.stepOutcomeTableHeaders}
                    layoutMode={DetailsListLayoutMode.fixedColumns}
                    constrainMode={ConstrainMode.unconstrained}
                />
            </div>

            {/* Right Panel - Bottom Stack - Step Data Cells (scroll driver) */}
            <div
                ref={rightBottomPaneRef}
                onScroll={(e) => {
                    handleScroll('vertical', 'rightBottom')(e);
                    handleScroll('horizontal', 'rightBottom')(e);
                }}
                style={{
                    maxHeight: '100%',
                    overflowY: 'auto',
                    position: 'relative',
                    gridRow: 2,
                    gridColumn: 2,
                    overflow: 'auto',
                }}
            >
                <DetailsList
                    items={items}
                    columns={restColumns}
                    groups={groups}
                    selectionMode={SelectionMode.none}
                    layoutMode={DetailsListLayoutMode.fixedColumns}
                    constrainMode={ConstrainMode.unconstrained}
                    isHeaderVisible={false}
                    className={stepOutcomeTableClasses.hideGroupHeaderTitle}
                    onRenderField={(fieldProps, defaultRender) => {

                        if (!fieldProps) {
                            return null;
                        }
                        const { item, column, itemIndex } = fieldProps;
                        const cellValue = column.fieldName ? item[column.fieldName] : undefined;
                        const stepData: StepOutcomeTableEntry = cellValue as StepOutcomeTableEntry;
                        const id = `cell-${itemIndex}-${column.key}`;

                        return (
                            <div id={id} key={id} style={{ paddingLeft: 0, cursor: 'pointer' }} onClick={() => onCellClick?.(stepData)}>
                                {defaultRender?.(fieldProps)}
                            </div>
                        );
                    }}
                />
            </div>
            <IncrementalRefreshIndicatorPanel handler={handler} />
        </div>
    );
};

/**
 * React Component that acts as a observable binder for data handler updates, and allows for easy swapping of other table types.
 */
const StepOutcomeTableComponent: React.FC<StepOutcomeTableProps> = observer(({ handler, onCellSelected }) => {
    handler.updated;
    const table = GenerateFluentUITable(handler.StepOutcomeTableData, onCellSelected);

    return (
        <Stack>
            {handler.isInFullDataRefresh ? <Spinner size={SpinnerSize.large} /> : table}
        </Stack>
    );
});

/**
 * React Component that represents the overall Step Outcome Table view.
 * @param StepOutcomeViewProps The filter to use for the step outcome, and the refresh cadence of the data.
 * @returns React Component.
 */
export const StepOutcomeView: React.FC<StepOutcomeViewProps> = ({ filter, refreshTime }) => {
    useEffect(() => {
        handler.start();

        return () => {
            handler.stop();
        };

    }, []);

    useEffect(() => {
        handler.setFilter(filter);
    }, [filter]);

    useEffect(() => {
        if (refreshTime) {
            handler.setRefreshTime(refreshTime);
        }
    }, [refreshTime]);

    const [selectedItem, setSelectedItem] = useState<StepOutcomeTableEntry | null>(null);

    return (
        <Stack>
            <Stack>
                {selectedItem && (<StepOutcomeFocusModal item={selectedItem} onDismiss={() => setSelectedItem(null)} />)}
                <StepOutcomeTableComponent handler={handler} filters={filter} onCellSelected={setSelectedItem} />
            </Stack>
        </Stack>
    );
};

// #endregion -- View Components --

// #region -- Script --

const DEFAULT_POLL_TIME = 120000;
const handler = new StepOutcomeDataHandler(DEFAULT_POLL_TIME);

// #endregion -- Script --