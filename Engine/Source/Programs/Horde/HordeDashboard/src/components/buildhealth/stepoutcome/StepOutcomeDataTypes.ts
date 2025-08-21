// Copyright Epic Games, Inc. All Rights Reserved.

import { GetStepResponse, IssueData } from "horde/backend/Api";
import { computeDuration, DURATION_NOT_SET, formatDurationFromMs, toDate } from "./StepOutcomeUtilities";

const KEY_SEPARATOR: string = "::";

/*
 * Convenience type to fold in extra metadata relevant for the StepResponse.
 */
export type StepReponseData = GetStepResponse & {
    stepDurationMs: number;
}

/**
 * Model for a table entry.
 */
export class StepOutcomeTableEntry {
    // #region -- Public Members --

    change?: number;
    stepResponse: StepReponseData;
    jobId: string;
    jobName: string;
    streamId: string;
    jobCreateTime: string;
    issuesData: IssueData[] = [];

    // #endregion -- Public Members --

    // #region -- Constructor --

    /**
     * Constructor.
     * @param stepResponse The step response object for the table entry.
     * @param jobId The owning job's Id.
     * @param jobName The owning job's name.
     * @param streamId The owning streams's Id.
     * @param jobCreateTime The owning job's create time.
     * @param change The change associated with the stepResponse.
     */
    constructor(stepResponse: GetStepResponse, jobId: string, jobName: string, streamId: string, jobCreateTime: string, change?: number) {
        if (change !== undefined) {
            this.change = change;
        }

        this.stepResponse = { ...stepResponse, stepDurationMs: computeDuration(stepResponse.startTime, stepResponse.finishTime) };
        this.jobId = jobId;
        this.jobName = jobName;
        this.streamId = streamId;
        this.jobCreateTime = jobCreateTime
    }

    // #endregion -- Constructor --

    // #region -- Public API --

    /**
     * Gets the duration of the underyling @see StepReponseData in string representation.
     * @returns The string representation of the step duration.
     */
    getDurationString(): string {
        let durationStr: string = this.stepResponse.state === "Skipped" ? "N/A" : "Ongoing";

        if (this.stepResponse.stepDurationMs != DURATION_NOT_SET) {
            durationStr = formatDurationFromMs(this.stepResponse.stepDurationMs);
        }

        return durationStr;
    }
    // #endregion -- Public API --
}

/**
 * Encodes a step outcome table entry to a stream qualified step name.
 * Note: The template is not included in the hierarchy qualification since two separate templates within the same stream will collocate the same step row.
 * @param stepOutcomeTableEntry The stepOutcomeTableEntry to encode.
 * @returns The hierarchical stream qualified step name.
 */
function encodeStepName(stepOutcomeTableEntry: StepOutcomeTableEntry) {
    return `${stepOutcomeTableEntry.streamId.toLocaleLowerCase()}${KEY_SEPARATOR}${stepOutcomeTableEntry.stepResponse.name.toLocaleLowerCase()}`;
}

/**
 * Encodes a step outcome table entry to a stream qualified step name.
 * Note: The template is not included in the hierarchy qualification since two separate templates within the same stream will collocate the same step row.
 * @param stepNameHeader The stepNameHeader to encode.
 * @returns The hierarchical stream qualified step name.
 */
export function encodeStepNameFromStepNameHeader(stepNameHeader: StepNameHeader) {
    return `${stepNameHeader.streamId.toLocaleLowerCase()}${KEY_SEPARATOR}${stepNameHeader.stepName.toLocaleLowerCase()}`;
}

/**
 * Data struct that represents a change header. This header contains associated data related to rendering & ordering the header.
 */
export type ChangeHeader = {
    change: number;
    date?: string;
}

/**
 * Data struct that represents a step name header. This header contains associated data related to rendering & ordering the header.
 */
export type StepNameHeader = {
    stepName: string;
    streamId: string;
}

/**
 * Model for the StepOutcomeTable.
 */
export class StepOutcomeTable {
    // #region -- Public Members --

    /**
     * Change column headers.
     */
    changeColLookup: Map<number, number> = new Map<number, number>();
    changeColHeaders: ChangeHeader[] = [];

    /**
     * Step name row headers.
     */
    stepRowLookup: Map<string, number> = new Map<string, number>();
    stepNameRowHeaders: StepNameHeader[] = [];

    tableStreamMetadata: Map<string, number> = new Map<string, number>();

    /**
     * Table data structure
     */
    tableEntries: (StepOutcomeTableEntry | null)[][] = [];

    // #endregion --  Public Members --

    // #region -- Private API --

    private ensureRow(source: (StepOutcomeTableEntry | null)[], targetSize: number) {
        while (targetSize > source.length) {
            source.push(null);
        }
    }

    private annotateStreamRow(streamId: string) {
        let priorCount: number = this.tableStreamMetadata.get(streamId) ?? 0;
        if (priorCount) {
            this.tableStreamMetadata.set(streamId, priorCount);
        }
        priorCount = priorCount + 1;
        this.tableStreamMetadata.set(streamId, priorCount);
    }

    // #endregion -- Private API --

    // #region -- Public API --

    /**
     * Resets the table data. This will remove all data from the container.
     */
    reset(): void {
        this.tableEntries = [];
        this.stepNameRowHeaders = [];
        this.stepRowLookup.clear();
        this.changeColHeaders = [];
        this.changeColLookup.clear();
        this.tableStreamMetadata.clear();
    }

    /**
     * Adds a new entry to the table data.
     * @param tableEntry The table entry to add to the data table.
     * @returns If tableEntry parameter is invalid, returns.
     */
    addEntry(tableEntry: StepOutcomeTableEntry): void {
        if (tableEntry.change === undefined) {
            return;
        }

        const normalizedStepName = encodeStepName(tableEntry);

        // Resolve or create row index
        let insertionRow = this.stepRowLookup.get(normalizedStepName);
        if (insertionRow === undefined) {
            this.annotateStreamRow(tableEntry.streamId);
            insertionRow = this.stepNameRowHeaders.length;
            this.stepRowLookup.set(normalizedStepName, insertionRow);
            this.stepNameRowHeaders.push({ streamId: tableEntry.streamId, stepName: tableEntry.stepResponse.name });
        }

        // Resolve or create column index
        let insertionCol = this.changeColLookup.get(tableEntry.change);
        if (insertionCol === undefined) {
            insertionCol = this.changeColHeaders.length;
            this.changeColLookup.set(tableEntry.change, insertionCol);
            this.changeColHeaders.push({ change: tableEntry.change, date: tableEntry.jobCreateTime });

            for (const row of this.tableEntries) {
                if (row) {
                    this.ensureRow(row, this.changeColHeaders.length);
                }
            }
        }

        // Ensure the row exists and is padded
        if (this.tableEntries[insertionRow] === undefined) {
            this.tableEntries[insertionRow] = Array(this.changeColHeaders.length).fill(null);
        } else {
            this.ensureRow(this.tableEntries[insertionRow], this.changeColHeaders.length);
        }

        const existingEntry = this.tableEntries[insertionRow][insertionCol];
        if (existingEntry !== null) {
            console.warn(`Duplicate entry for step new (${tableEntry.streamId}::${tableEntry.jobName}::${tableEntry.jobId}::${tableEntry.stepResponse.name} (pre-existing: ${existingEntry.streamId}::${existingEntry.jobName}::${existingEntry.jobId}::${existingEntry.stepResponse.name})) and change ("${tableEntry.change}" (${existingEntry.change})). Ambiguous selector needed.`, {
                existingEntry,
                newEntry: tableEntry
            });
            return;
        }

        this.tableEntries[insertionRow][insertionCol] = tableEntry;
    }

    /**
     * Gets the Table Entries for a given step name.
     * @param rowName The step name to obtain.
     * @returns * Generator of TableEntries.
     */
    getStepOutputRow(rowName: string): Generator<StepOutcomeTableEntry>;
    getStepOutputRow(rowIndex: number): Generator<StepOutcomeTableEntry>;
    *getStepOutputRow(row: string | number): Generator<StepOutcomeTableEntry> {
        let rowIdx: number | undefined;

        if (typeof row === 'string') {
            rowIdx = this.stepRowLookup.get(row);
        } else {
            rowIdx = row;
        }

        if (rowIdx === undefined || rowIdx < 0 || rowIdx >= this.tableEntries.length) {
            return;
        }

        let rowEntries = this.tableEntries[rowIdx];

        for (const entry of this.changeColHeaders) {
            let colIdx = this.changeColLookup.get(entry.change);
            if (colIdx === undefined) {
                continue;
            }

            const value = rowEntries[colIdx];
            if (value !== null && value !== undefined) {
                yield value;
            }
        }
    }

    /**
     * Gets the Table Entries for the given change.
     * @param changeNumber The change number.
     * @returns All Table Entries for the specific change.
     */
    *getChangeColumn(changeNumber: number): Generator<StepOutcomeTableEntry> {

        let colIdx: (number | undefined) = this.changeColLookup.get(changeNumber);
        if (colIdx === undefined) {
            return;
        }

        for (const entry of this.stepNameRowHeaders) {
            let rowIdx: (number | undefined) = this.stepRowLookup.get(encodeStepNameFromStepNameHeader(entry));
            if (rowIdx === undefined) {
                continue;
            }

            let tableEntry: (StepOutcomeTableEntry | null) = this.tableEntries[rowIdx][colIdx];
            if (tableEntry !== null) {
                yield tableEntry;
            }
        }
    }

    /**
     * Sets the table data's change (column) order.
     * @param ascending True for ascending order; false for descending order.
     */
    orderTableDataByChange(ascending: boolean): void {
        this.changeColHeaders.sort((a, b) => ascending ? a.change - b.change : b.change - a.change);
    }

    /**
     * Sets the table data's step (row) order.
     * @param ascending True for ascending order; false for descending order.
     */
    orderTableDataByStepName(ascending: boolean): void {
        this.stepNameRowHeaders.sort((a, b) => {
            if (a < b) return ascending ? -1 : 1;
            if (a > b) return ascending ? 1 : -1;
            return 0;
        });
    }

    // #endregion -- Public API --
}