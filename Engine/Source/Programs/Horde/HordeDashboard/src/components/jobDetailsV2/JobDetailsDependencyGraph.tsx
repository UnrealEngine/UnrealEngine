// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { observer } from "mobx-react-lite";
import React, { useCallback, useEffect, useMemo, useState } from "react";
import { useLocation } from "react-router-dom";
import backend from "../../backend";
import { JobDependencyGraphModal } from "../jobDependencyGraph/JobDependencyGraphModal";
import type {
   GraphAggregates,
   JobCancellation,
   JobDependencyGraphData,
   JobDependencyGraphNavigation,
   JobDependencyGraphSelection,
} from "../jobDependencyGraph/JobDependencyGraphTypes";
import { mirrorGraphSelection, readGraphSelection, withGraphParams } from "../jobDependencyGraph/routing/JobDependencyGraphUrl";
import { JobDetailsV2 } from "./JobDetailsViewCommon";

const LOADING: GraphAggregates = { status: "loading" };

export type JobDetailsDependencyGraphModalProps = {
   jobDetails: JobDetailsV2;
   onDismiss: () => void;
};

/** The dependency graph modal for the job details page, fed from the page's live JobDetailsV2 store. */
export const JobDetailsDependencyGraphModal: React.FC<JobDetailsDependencyGraphModalProps> = observer(({ jobDetails, onDismiss }) => {
   // Re-render when a poll processes new job data, and when polling fails.
   jobDetails.subscribe();
   jobDetails.subscribeToRoot();

   const location = useLocation();
   const { jobId, jobData, batches, labels, jobError } = jobDetails;
   const aggregates = useAggregates(jobId, jobData?.graphHash);
   const jobCancellation = useJobCancellation(jobData?.cancellationReason, jobData?.abortedByUserInfo?.name);

   // batches and labels are replaced only when a poll brings a newer job snapshot.
   const data = useMemo<JobDependencyGraphData>(() => ({
      batches,
      labels: labels.filter(label => !label.default).map(label => label.stateResponse),
      defaultLabel: labels.find(label => label.default)?.stateResponse,
      aggregates,
      jobCancellation,
      error: jobError,
   }), [aggregates, batches, jobCancellation, jobError, labels]);

   // The selection is read from the URL once, when the graph opens, and mirrored back for sharing.
   const [selection, setSelection] = useState<JobDependencyGraphSelection>(() => readGraphSelection(location.search));
   const changeSelection = useCallback((next: JobDependencyGraphSelection) => {
      setSelection(next);
      mirrorGraphSelection(next);
   }, []);

   const navigation = useMemo<JobDependencyGraphNavigation>(() => {
      if (!jobId) {
         return {};
      }
      const jobPage = (key: "step" | "batch", id: string) => {
         const params = new URLSearchParams(withGraphParams(location.search));
         params.delete("step");
         params.delete("batch");
         params.set(key, id);
         return { pathname: `/job/${jobId}`, search: `?${params}` };
      };
      return {
         stepLink: id => jobPage("step", id),
         batchLink: id => jobPage("batch", id),
         agentLink: id => ({ pathname: "/agents", search: `?agentId=${encodeURIComponent(id)}` }),
      };
   }, [jobId, location.search]);

   return <JobDependencyGraphModal
      title={jobData?.name}
      data={data}
      navigation={navigation}
      selection={selection}
      onSelectionChange={changeSelection}
      onDismiss={onDismiss}
   />;
});

/** Aggregates live in the job's graph, which the server replaces when the job's setup step expands it. */
function useAggregates(jobId: string | undefined, graphHash: string | undefined): GraphAggregates {
   const key = jobId ? `${jobId}:${graphHash ?? ""}` : undefined;
   const [result, setResult] = useState<{ key: string; aggregates: GraphAggregates }>();

   useEffect(() => {
      if (!jobId || !key) {
         return;
      }
      let active = true;
      backend.getJobGraph(jobId, "hash,aggregates")
         .then(graph => {
            if (active) {
               setResult({ key, aggregates: { status: "loaded", aggregates: graph.aggregates ?? [] } });
            }
         })
         .catch(error => {
            console.error("Failed to load job graph aggregates", error);
            if (active) {
               setResult({ key, aggregates: { status: "failed" } });
            }
         });
      return () => { active = false; };
   }, [jobId, key]);

   return result && result.key === key ? result.aggregates : LOADING;
}

function useJobCancellation(reason: string | undefined, by: string | undefined): JobCancellation | undefined {
   return useMemo(() => reason ? { reason, by } : undefined, [by, reason]);
}
