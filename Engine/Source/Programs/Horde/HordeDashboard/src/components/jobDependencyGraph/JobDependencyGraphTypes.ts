// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { GetAggregateResponse, GetBatchResponse, GetLabelStateResponse } from "../../backend/Api";

/** Aggregate membership comes from the job's graph, which is loaded separately from the job. */
export type GraphAggregates =
   | { status: "loading" }
   | { status: "loaded"; aggregates: readonly GetAggregateResponse[] }
   | { status: "failed" };

export type JobCancellation = { reason: string; by?: string };

/** One snapshot of the job, supplied by the page that owns the job data. */
export type JobDependencyGraphData = {
   batches: readonly GetBatchResponse[];
   /** Labels in job order. Their indexes are the graph's label indexes, followed by the default label. */
   labels: readonly GetLabelStateResponse[];
   /** Steps not covered by any other label. */
   defaultLabel?: GetLabelStateResponse;
   aggregates: GraphAggregates;
   /** Set when the whole job was cancelled. */
   jobCancellation?: JobCancellation;
   /** Set when live updates have stopped; the last snapshot stays visible. */
   error?: string;
};

export type JobDependencyGraphNavigationTarget = { pathname: string; search?: string };

/** Link targets for the inspector. Omit a resolver to show that value as plain text. */
export type JobDependencyGraphNavigation = {
   stepLink?: (stepId: string) => JobDependencyGraphNavigationTarget | undefined;
   batchLink?: (batchId: string) => JobDependencyGraphNavigationTarget | undefined;
   agentLink?: (agentId: string) => JobDependencyGraphNavigationTarget | undefined;
};

/** The graph's shareable view state. It's controlled: the host decides where it lives. */
export type JobDependencyGraphSelection = {
   selectedNodeId?: string;
   labelIndex?: number;
};
