// Copyright Epic Games, Inc. All Rights Reserved.

import { ConstrainMode, DetailsList, DetailsListLayoutMode, IColumn, IGroup, Label, mergeStyleSets, SelectionMode, Stack, TooltipHost } from "@fluentui/react";
import { Text } from '@fluentui/react/lib/Text';
import { useEffect, useRef, useState } from "react";
import { StepOutcomeDataHandler } from "./StepOutcomeDataHandler";
import { encodeStepNameFromStepNameHeader, StepNameHeader, StepOutcomeTable, StepOutcomeTableEntry } from "./StepOutcomeDataTypes";
import { getCellStyle, IncrementalRefreshIndicatorPanel, ROW_HEADER_NAME, sharedBorderStyle } from "./StepOutcomeSharedUIComponents";

type StepOutcomeFluentRow = {
    [ROW_HEADER_NAME]: StepNameHeader;
    [change: string]: StepOutcomeTableEntry | StepNameHeader | string | undefined;
};

// #region -- Styles --

const stepOutcomeTooltipClasses = mergeStyleSets(sharedBorderStyle);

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

// #endregion -- Styles --

// #region -- Fluent Helpers --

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
                            <Label>Change:</Label>
                            <Text style={{ paddingLeft: 8 }}>{changeHeader.change}</Text>
                            <Label>Date (UTC):</Label>
                            <Text style={{ paddingLeft: 8 }} >{new Date(changeHeader.date!).toISOString()}</Text>
                            <Label>Date (Local):</Label>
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
                            <Text className={stepOutcomeTooltipClasses.bottomBorder} style={{ paddingLeft: 8 }}>{changeHeader.change}</Text>
                            {entry && (
                                <>
                                    <Label>Duration:</Label>
                                    <Text style={{ paddingLeft: 8 }}>{entry.getDurationString()}</Text>
                                    <Label>State:</Label>
                                    <Text className={stepOutcomeTooltipClasses.bottomBorder} style={{ paddingLeft: 8 }}>{entry.stepResponse.state}</Text>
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
function getFluentRows(stepOutcomeTable: StepOutcomeTable, handler: StepOutcomeDataHandler): StepOutcomeFluentRow[] {
    let items: StepOutcomeFluentRow[] = [];

    for (let i: number = 0; i < stepOutcomeTable.stepNameRowHeaders.length; ++i) {
        let rows: StepOutcomeTableEntry[] = [...handler.StepOutcomeTableData.getStepOutputRow(encodeStepNameFromStepNameHeader(stepOutcomeTable.stepNameRowHeaders[i]))];
        let fluentRowEntry: StepOutcomeFluentRow = { [ROW_HEADER_NAME]: stepOutcomeTable.stepNameRowHeaders[i] };
        for (let y: number = 0; y < rows.length; ++y) {
            let tableEntry: StepOutcomeTableEntry = rows[y];
            if (!tableEntry) {
                continue;
            }
            if (tableEntry.change === undefined) {
                continue;
            }
            fluentRowEntry[tableEntry.change!.toString()] = tableEntry;
        }
        items.push(fluentRowEntry);
    }

    return items;
}

// #endregion -- Fluent Helpers --

/**
 * Function to create a FLuent UI format table for the step outcome table.
 * @param stepOutcomeTable The data to base the table off of.
 * @param handler The data handler used to query step outcome data.
 * @param onCellSelected Cell selected callback.
 * @returns React Component.
 */
function GenerateFluentUITable(stepOutcomeTable: StepOutcomeTable, handler: StepOutcomeDataHandler, onCellClick: any): JSX.Element {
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
    const items = getFluentRows(stepOutcomeTable, handler);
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
 * React Component that represents the provided stepOutcomeTable. This is a Fluent UI table.
 * @param stepOutcomeTable The data to base the table off of.
 * @param handler The data handler used to query step outcome data.
 * @param onCellSelected Cell selected callback.
 * @returns React Component.
 */
export const StepOutcomeFluentUITable: React.FC<{
    stepOutcomeTable: StepOutcomeTable;
    handler: StepOutcomeDataHandler;
    onCellSelected: any;
}> = ({ stepOutcomeTable, handler, onCellSelected }) => {
    return GenerateFluentUITable(stepOutcomeTable, handler, onCellSelected);
};