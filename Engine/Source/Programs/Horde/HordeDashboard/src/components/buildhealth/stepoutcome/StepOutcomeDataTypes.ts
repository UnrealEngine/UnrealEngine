// Copyright Epic Games, Inc. All Rights Reserved.

import { GetStepResponse } from "horde/backend/Api";

/**
 * Model for a table entry.
 */
export class StepOutcomeTableEntry {
    // #region -- Public Members --

    change?: number;
    stepResponse: GetStepResponse;
    jobId: string;
    jobName: string;
    streamId: string;

    // #endregion -- Public Members --

    // #region -- Constructor --

    /**
     * Constructor.
     * @param stepResponse The step response object for the table entry.
     * @param jobId The owning job's Id.
     * @param jobName The owning job's name.
     * @param streamId The owning streams's Id.
     * @param change The change associated with the stepResponse.
     */
    constructor(stepResponse: GetStepResponse, jobId: string, jobName: string, streamId: string, change?: number) {
        this.stepResponse = stepResponse;
        if (change !== undefined) {
            this.change = change;
        }
        this.jobId = jobId;
        this.jobName = jobName;
        this.streamId = streamId;
    }

    // #endregion -- Constructor --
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
    changeColHeaders: number[] = [];

    /**
     * Step name row headers.
     */
    stepRowLookup: Map<string, number> = new Map<string, number>();
    stepNameRowHeaders: string[] = [];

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

        const normalizedStepName = tableEntry.stepResponse.name.toLocaleLowerCase();

        // Resolve or create row index
        let insertionRow = this.stepRowLookup.get(normalizedStepName);
        if (insertionRow === undefined) {
            insertionRow = this.stepNameRowHeaders.length;
            this.stepRowLookup.set(normalizedStepName, insertionRow);
            this.stepNameRowHeaders.push(tableEntry.stepResponse.name);
        }

        // Resolve or create column index
        let insertionCol = this.changeColLookup.get(tableEntry.change);
        if (insertionCol === undefined) {
            insertionCol = this.changeColHeaders.length;
            this.changeColLookup.set(tableEntry.change, insertionCol);
            this.changeColHeaders.push(tableEntry.change);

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
            console.warn(`Duplicate entry for step new (${tableEntry.jobName}::${tableEntry.jobId}::${tableEntry.stepResponse.name} (pre-existing: ${existingEntry.jobName}::${existingEntry.jobId}::${existingEntry.stepResponse.name})) and change ("${tableEntry.change}" (${existingEntry.change})). Ambiguous selector needed.`, {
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
            let colIdx = this.changeColLookup.get(entry);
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
            let rowIdx: (number | undefined) = this.stepRowLookup.get(entry);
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
        this.changeColHeaders.sort((a, b) => ascending ? a - b : b - a);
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