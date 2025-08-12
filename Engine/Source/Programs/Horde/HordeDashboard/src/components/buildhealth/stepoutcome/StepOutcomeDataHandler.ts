// Copyright Epic Games, Inc. All Rights Reserved.

import { GetJobResponse, JobStreamQuery } from "horde/backend/Api";
import { PollBase } from "horde/backend/PollBase";
import { StepOutcomeTable, StepOutcomeTableEntry } from "./StepOutcomeDataTypes";
import backend from "horde/backend";

// #region -- API Data Types & Utilities --

/**
 * Data structure that controls the filtering & queries of the Data Handler.
 */
export interface StepOutcomeFilters {
    streams: string[];
    jobs?: string[];
    steps?: string[];
    dateRange?: { start: Date; end: Date };
    changelistCount?: number;
}

// #endregion -- API Data Types & Utilities --

/**
 * Data handler for all step outcome data used for step outcomes.
 * @todo Data sharing & caching would ideally occur between the BuildHealth View & Step Outcome.
 */
export class StepOutcomeDataHandler extends PollBase {
    private readonly STREAM_JOBS_FILTER = "id,streamId,name,change,templateId,state,createTime,updateTime,batches,preflightDescription,cancellationReason";

    // #region -- Private Members -- 

    activeFilter: StepOutcomeFilters;
    jobData: GetJobResponse[] = [];
    stepOutcomeTableData: StepOutcomeTable = new StepOutcomeTable();

    //#endregion -- Private Members

    // #region -- Constructor --

    /**
     * Cosntructs a StepOutcomeDataHandler.
     * @param pollTime The initial poll refresh time.
     */
    constructor(pollTime: number) {
        super(pollTime);
    }

    //#endregion -- Constructor --

    // #region -- Interface --

    async poll(): Promise<void> {
        if (
            this.activeFilter === undefined ||
            !this.activeFilter.streams?.length ||
            !this.activeFilter.jobs?.length
        ) {
            this.stepOutcomeTableData.reset();
            return;
        }

        this.stepOutcomeTableData.reset();

        const stepSet = new Set(this.activeFilter.steps?.map(s => s.toLowerCase()));
        const jobList = this.activeFilter.jobs ?? [];
        const streamList = this.activeFilter.streams ?? [];
        const changelistCount = this.activeFilter.changelistCount ?? 90;
        const queries: { streamId: string; query: JobStreamQuery }[] = [];

        for (const streamId of streamList) {
            for (const job of jobList) {
                const query: JobStreamQuery = {
                    template: [job],
                    count: changelistCount,
                    filter: this.STREAM_JOBS_FILTER
                };
                queries.push({ streamId, query });
            }
        }

        // Parallelize backend calls
        const results = await Promise.all(
            queries.map(({ streamId, query }) => backend.getStreamJobs(streamId, query))
        );

        // Flatten all jobData
        this.jobData = results.flat();

        // Process all job responses
        for (const jobResponse of this.jobData) {
            const batchResponses = jobResponse.batches ?? [];
            for (const batch of batchResponses) {
                for (const step of batch.steps) {
                    if (
                        stepSet.size === 0 ||
                        stepSet.has(step.name.toLowerCase())
                    ) {
                        this.stepOutcomeTableData.addEntry(
                            new StepOutcomeTableEntry(step, jobResponse.id, jobResponse.name, jobResponse.streamId, jobResponse.change)
                        );
                    }
                }
            }
        }

        this.stepOutcomeTableData.orderTableDataByChange(true);
        this.setUpdated();

        return Promise.resolve();
    }

    // #endregion -- Interface --

    // #region -- Public API  --

    /**
     * Sets a new filter for the handler, which will control the underlying dataset.
     * @param filter The new filter to use.
     */
    setFilter(filter: StepOutcomeFilters) {
        this.activeFilter = filter;
        this.poll();
    }

    /**
     *  Sets a new refresh time for the handler, in ms.
     * @param newRefreshTime The new refresh rate.
     */
    setRefreshTime(newRefreshTime: number) {
        this.pollTime = newRefreshTime;
    }

    // #endregion -- Public API  --
}