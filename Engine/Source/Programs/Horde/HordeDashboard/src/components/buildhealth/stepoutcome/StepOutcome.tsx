// Copyright Epic Games, Inc. All Rights Reserved.

import { Stack, DetailsList, IColumn, mergeStyleSets, SelectionMode, TooltipHost, DetailsListLayoutMode, ConstrainMode, Dialog, DialogType } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import { getHordeStyling } from 'horde/styles/Styles';
import React, { useEffect, useRef, useState } from 'react';
import { Text } from '@fluentui/react/lib/Text';
import { StepOutcomeTable, StepOutcomeTableEntry } from "./StepOutcomeDataTypes";
import { StepOutcomeFilters, StepOutcomeDataHandler } from "./StepOutcomeDataHandler";

// #region -- UI Helper Methods --

/**
 * Produces Fluent UI compatible columns from the provided Step Outcome Table.
 * @param stepOutcomeTable The step outcome table to use in producing Fluent UI columns.
 * @returns The Fluent UI compatible columns.
 */
function getFluentColumns(stepOutcomeTable: StepOutcomeTable): IColumn[] {
    const columns: IColumn[] = [
        {
            key: 'stepName',
            name: '',
            fieldName: 'stepName',
            minWidth: 300,
            onRender: (item) => {
                return (
                    <TooltipHost content={`Step: ${item.stepName}`}>
                        <div style={{ whiteSpace: 'normal', wordWrap: 'break-word', minHeight: 20, maxHeight: 20 }}>
                            {item.stepName}
                        </div>
                    </TooltipHost>
                );
            },
        }
    ];

    for (let i: number = 0; i < stepOutcomeTable.changeColHeaders.length; ++i) {
        let change = stepOutcomeTable.changeColHeaders[i];
        columns.push({
            key: change.toString(),
            name: change.toString(),
            fieldName: change.toString(),
            minWidth: 10,
            onRender: (item: any) => {
                const entry = item[change.toString()] as StepOutcomeTableEntry | null;
                let bgColor = 'transparent';

                if (entry) {
                    let retrievedCellStype = getCellStyle(entry);
                    bgColor = retrievedCellStype.bgColor;
                }

                return (
                    <div
                        title={
                            `Change: ${change}\nJob: ${entry?.jobName}\nStep: ${entry?.stepResponse.name}`}
                        className={stepOutcomeTableClasses.fillLink}
                        style={{
                            backgroundColor: bgColor,
                            minHeight: 20, maxHeight: 20,
                            minWidth: 20, maxWidth: 20,
                        }}
                    >
                        &nbsp;
                    </div>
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
function getFluentRows(stepOutcomeTable: StepOutcomeTable): any[] {
    let items: StepOutcomeFluentRow[] = [];

    for (let i: number = 0; i < stepOutcomeTable.stepNameRowHeaders.length; ++i) {
        let rows: StepOutcomeTableEntry[] = [...handler.stepOutcomeTableData.getStepOutputRow(stepOutcomeTable.stepNameRowHeaders[i].toLocaleLowerCase())];
        let fluentRowEntry: StepOutcomeFluentRow = { 'stepName': stepOutcomeTable.stepNameRowHeaders[i] };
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
    stepName: string;
    [change: string]: StepOutcomeTableEntry | string | undefined;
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

const stepOutcomeTableClasses = mergeStyleSets({
    stepOutcomeTableHeaders: {
        selectors: {
            '.ms-DetailsList-headerWrapper': {
                position: 'sticky'
            },
            '.ms-DetailsHeader-cellTitle': {
                writingMode: 'vertical-rl',
                transform: 'rotate(190deg)',
                whiteSpace: 'nowrap',
                textAlign: 'center',
                padding: '4px 2px',
                paddingBottom: '10px',
                width: '36px !important',
                userSelect: 'text',
            },
            '.ms-DetailsHeader': {
                minHeight: '80px',
                lineHeight: 'normal',
            },
            '.ms-DetailsHeader-cell': {
                verticalAlign: 'bottom'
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
                paddingLeft: '0 !important'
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
                paddingLeft: '0 !important'
            }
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
                transform: 'rotate(190deg)',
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
    fillLink: {
        color: 'inherit',
        padding: '2px',
        boxSizing: 'border-box',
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
    let duration: string = "Ongoing";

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
            <Stack tokens={{ childrenGap: 8 }}>
                {[
                    ['Date', startDate?.toDateString()],
                    ['Stream', item.streamId],
                    ['Code Change', item.change],
                    ['Job', item.jobName],
                    ['Step', item.stepResponse.name],
                    ['Duration', duration],
                    ['Outcome', item.stepResponse.outcome],
                    ['Job Link', <a href={`/job/${item.jobId}`} target="_blank" rel="noopener noreferrer">View Job</a>],
                    ['Step Link', <a href={`/job/${item.jobId}?step=${item.stepResponse.id}`} target="_blank" rel="noopener noreferrer">View Step</a>]
                ].map(([label, value]) => (
                    <Stack horizontal tokens={{ childrenGap: 12 }}>
                        <Text styles={{ root: { fontWeight: '600', minWidth: 100 } }}>{label}:</Text>
                        <Text>{value}</Text>
                    </Stack>
                ))}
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
    if (!entry) return { bgColor: "grey" };

    const { stepResponse } = entry;
    const { outcome, state } = stepResponse;

    let bgColor = "grey";
    if (["Aborted", "Completed", "Skipped"].includes(state)) {
        if (outcome === "Failure") bgColor = state === "Skipped" ? "black" : "red";
        else if (outcome === "Warnings") bgColor = "yellow";
        else if (outcome === "Success") bgColor = "lightgreen";
    }

    return { bgColor };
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
                                    {col}
                                </div>
                            </th>
                        ))}
                    </tr>
                </thead>
                <tbody>
                    {stepOutcomeTable.stepNameRowHeaders.slice(0, 20).map((key, rIdx) => (
                        <tr key={rIdx} style={{ height: '40px' }}>
                            <td
                                title={key}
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
                                {key}
                            </td>
                            {[...stepOutcomeTable.getStepOutputRow(key.toLocaleLowerCase())]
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

    const handleScroll = (direction: 'vertical' | 'horizontal', source: 'left' | 'rightTop' | 'rightBottom') =>
        (e: React.UIEvent<HTMLDivElement>) => {
            const scrollValue = direction === 'vertical' ? e.currentTarget.scrollTop : e.currentTarget.scrollLeft;
            const syncRef = direction === 'vertical' ? isSyncingVertical : isSyncingHorizontal;

            if (syncRef.current) return;
            syncRef.current = true;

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

            const targetRef = targetMap[direction][source];
            if (targetRef?.current) {
                if (direction === 'vertical') {
                    targetRef.current.scrollTop = scrollValue;
                } else {
                    targetRef.current.scrollLeft = scrollValue;
                }
            }

            requestAnimationFrame(() => {
                syncRef.current = false;
            });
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
        </div>
    );
};

/**
 * React Component that acts as a observable binder for data handler updates, and allows for easy swapping of other table types.
 */
const StepOutcomeTableComponent: React.FC<StepOutcomeTableProps> = observer(({ handler, onCellSelected }) => {
    handler.updated;
    return GenerateFluentUITable(handler.stepOutcomeTableData, onCellSelected);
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

const DEFAULT_POLL_TIME = 60000;
const handler = new StepOutcomeDataHandler(DEFAULT_POLL_TIME);

// #endregion -- Script --