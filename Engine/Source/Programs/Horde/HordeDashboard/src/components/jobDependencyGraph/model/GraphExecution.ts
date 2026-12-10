// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { GetStepResponse, JobStepBatchState, JobStepError, JobStepOutcome, JobStepState } from "../../../backend/Api";
import type { JobCancellation } from "../JobDependencyGraphTypes";
import type { DependencyKind } from "./DependencyEdges";
import type { DependencyGraphModel, DependencyNode } from "./JobDependencyGraphModel";

/** How one prerequisite relates to the step that depends on it. */
export type DependencyDisposition =
   | "satisfied"   // required input succeeded
   | "failed"      // required input finished without succeeding
   | "pending"     // not finished yet
   | "resolved"    // optional input or ordering constraint finished
   | "tolerated"   // optional input failed, which doesn't block the step
   | "unresolved"  // optional input or ordering constraint won't finish (skipped, aborted, cancelled)
   | "unknown";    // not returned, or completed without an outcome

export type DependencyEvidence = {
   edgeKey: string;
   disposition: DependencyDisposition;
   text: string;
};

export type ExecutionExplanation = {
   summary: string;
   /** Extra facts about the step or job that the summary doesn't already state. */
   notes: string[];
   /** Facts about the step's batch (errors, agent assignment). */
   batch: string[];
   /** One entry per incoming edge. */
   prerequisites: DependencyEvidence[];
};

/** Explains a step's state using only what the current job response contains. */
export function explainStepExecution(model: DependencyGraphModel, stepId: string, jobCancellation?: JobCancellation): ExecutionExplanation {
   const node = model.nodes.get(stepId);
   if (!node?.step) {
      return { summary: "This step wasn't returned by the server, so its state is unknown.", notes: [], batch: [], prerequisites: [] };
   }

   const step = node.step;
   const prerequisites = (model.incoming.get(stepId) ?? []).map(edge => {
      const disposition = dependencyDisposition(model.nodes.get(edge.prerequisiteId), edge.kind);
      return { edgeKey: edge.key, disposition, text: dispositionText(disposition, model.nodes.get(edge.prerequisiteId), edge.kind) };
   });
   const count = (disposition: DependencyDisposition) => prerequisites.filter(item => item.disposition === disposition).length;
   const summary = executionSummary(step, count("pending"), count("failed") > 0, count("unresolved") + count("unknown") > 0);

   return { summary, notes: executionNotes(step, summary, jobCancellation), batch: batchNotes(node), prerequisites };
}

function executionSummary(step: GetStepResponse, pending: number, requiredFailed: boolean, unresolved: boolean): string {
   if (step.state === JobStepState.Completed) {
      return step.outcome === JobStepOutcome.Unspecified ? "Completed without a reported outcome." : `Completed: ${step.outcome}.`;
   }
   if (step.abortRequested) {
      return `Cancellation requested${cancelledBy(step.cancellationReason, step.abortedByUserInfo?.name)}.`;
   }
   if (step.error === JobStepError.Paused) {
      return "Paused.";
   }
   if (step.error === JobStepError.TimedOut) {
      return "Timed out.";
   }

   switch (step.state) {
      case JobStepState.Waiting:
         if (pending) {
            return `Waiting for ${pending} prerequisite${pending === 1 ? "" : "s"} to finish.`;
         }
         if (requiredFailed || unresolved) {
            return "Waiting, but no prerequisite is still running. Check the prerequisites below.";
         }
         return "All prerequisites have finished; waiting to be scheduled.";
      case JobStepState.Ready:
         return "Ready to run; waiting for an agent.";
      case JobStepState.Running:
         return "Running.";
      case JobStepState.Skipped:
         return requiredFailed ? "Skipped. A required prerequisite didn't succeed." : "Skipped.";
      case JobStepState.Aborted:
         return `Aborted${cancelledBy(step.cancellationReason, step.abortedByUserInfo?.name)}.`;
      default:
         return `${step.state}.`;
   }
}

function executionNotes(step: GetStepResponse, summary: string, jobCancellation?: JobCancellation): string[] {
   const notes: string[] = [];
   const cancellation = cancelledBy(step.cancellationReason, step.abortedByUserInfo?.name);
   const summaryMentionsCancellation = summary.startsWith("Cancellation requested") || summary.startsWith("Aborted");

   if (step.error === JobStepError.TimedOut && !summary.startsWith("Timed out")) {
      notes.push("Timed out.");
   }
   if (step.error === JobStepError.Paused && !summary.startsWith("Paused")) {
      notes.push("Paused.");
   }
   if (!summaryMentionsCancellation && step.abortRequested) {
      notes.push(`Cancellation was requested${cancellation}.`);
   } else if (!summaryMentionsCancellation && cancellation) {
      notes.push(`Cancellation reported${cancellation}.`);
   }
   if (jobCancellation) {
      notes.push(`The job was cancelled${cancelledBy(jobCancellation.reason, jobCancellation.by)}.`);
   }
   return notes;
}

function batchNotes(node: DependencyNode): string[] {
   const batch = node.batch;
   const notes: string[] = [];
   if (!batch) {
      return notes;
   }
   if (batch.error && batch.error !== "None") {
      notes.push(`Batch error: ${batch.error}.`);
   }
   if (batch.state === JobStepBatchState.Ready && !batch.agentId) {
      notes.push("The batch is waiting for an agent.");
   }
   if (batch.leaseOutcomeReasons?.length) {
      notes.push(`Lease outcome: ${batch.leaseOutcomeReasons.join(", ")}.`);
   }
   return notes;
}

function dependencyDisposition(node: DependencyNode | undefined, kind: DependencyKind): DependencyDisposition {
   const step = node?.step;
   if (!step) {
      return "unknown";
   }
   const completed = step.state === JobStepState.Completed;
   if (completed && step.outcome === JobStepOutcome.Unspecified) {
      return "unknown";
   }

   if (kind === "required-input") {
      if (completed) {
         return step.outcome === JobStepOutcome.Success || step.outcome === JobStepOutcome.Warnings ? "satisfied" : "failed";
      }
      return step.state === JobStepState.Skipped || step.state === JobStepState.Aborted ? "failed" : "pending";
   }
   if (completed) {
      return kind === "optional-input" && step.outcome === JobStepOutcome.Failure ? "tolerated" : "resolved";
   }
   if (step.abortRequested || step.state === JobStepState.Skipped || step.state === JobStepState.Aborted) {
      return "unresolved";
   }
   return "pending";
}

function dispositionText(disposition: DependencyDisposition, node: DependencyNode | undefined, kind: DependencyKind): string {
   switch (disposition) {
      case "unknown":
         return node?.unavailable ? "Not returned by the server." : "Completed without a reported outcome.";
      case "satisfied":
         return "Succeeded.";
      case "failed":
         return "Didn't succeed.";
      case "pending":
         return node?.step?.abortRequested ? "Cancellation requested." : "Not finished yet.";
      case "resolved":
         return kind === "order" && node?.step?.outcome === JobStepOutcome.Failure
            ? "Failed, but this is only an ordering dependency."
            : "Finished.";
      case "tolerated":
         return "Failed, but this input is optional.";
      case "unresolved":
         return node?.step?.abortRequested ? "Cancellation requested." : "Won't finish (skipped or aborted).";
   }
}

function cancelledBy(reason?: string, userName?: string): string {
   return `${reason ? `: ${reason}` : ""}${userName ? ` by ${userName}` : ""}`;
}
