// #region -- Legend Component --

import { Stack, Label, TooltipHost, DirectionalHint } from "@fluentui/react";
import { JobStepState, JobStepOutcome } from "horde/backend/Api";
import { JobResponseData, StepOutcomeTableEntry } from "./StepOutcomeDataTypes";
import { getCellStyle, getCellAccents, getCellClasses } from "./StepOutcomeSharedUIComponents";

export const StepOutcomeLegend: React.FC = () => {
    const fakeSuccessEntry = {
        stepResponse: {
            state: JobStepState.Completed,
            outcome: JobStepOutcome.Success
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeFailureEntry = {
        stepResponse: {
            state: JobStepState.Completed,
            outcome: JobStepOutcome.Failure
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeWarningEntry = {
        stepResponse: {
            state: JobStepState.Completed,
            outcome: JobStepOutcome.Warnings
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeRunningEntry = {
        stepResponse: {
            state: JobStepState.Running,
            outcome: JobStepOutcome.Unspecified
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeRunningSummaryData = {
        summarizedOutcome: JobStepOutcome.Unspecified
    } as Partial<JobResponseData> as JobResponseData | undefined;

    const fakeSkippedEntry = {
        stepResponse: {
            state: JobStepState.Skipped,
            outcome: JobStepOutcome.Failure
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeSkippedSummaryData = {
        summarizedOutcome: JobStepOutcome.Failure
    } as Partial<JobResponseData> as JobResponseData | undefined;

    const fakeWaitingEntry = {
        stepResponse: {
            state: JobStepState.Waiting,
            outcome: JobStepOutcome.Success
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeReadyEntry = {
        stepResponse: {
            state: JobStepState.Ready,
            outcome: JobStepOutcome.Success
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeReadyWatingummaryData = {
        summarizedOutcome: JobStepOutcome.Unspecified
    } as Partial<JobResponseData> as JobResponseData | undefined;

    const fakeAbortedEntry = {
        stepResponse: {
            state: JobStepState.Aborted,
            outcome: JobStepOutcome.Failure
        }
    } as Pick<StepOutcomeTableEntry, "stepResponse"> as StepOutcomeTableEntry;

    const fakeAbortedFailureSummaryData = {
        summarizedOutcome: JobStepOutcome.Failure
    } as Partial<JobResponseData> as JobResponseData | undefined;

    const fakeAbortedWarningSummaryData = {
        summarizedOutcome: JobStepOutcome.Warnings
    } as Partial<JobResponseData> as JobResponseData | undefined;

    const fakeAbortedSuccessSummaryData = {
        summarizedOutcome: JobStepOutcome.Success
    } as Partial<JobResponseData> as JobResponseData | undefined;

    return (
        <Stack>
            <Label>Legend</Label>
            <Stack>
                <table>
                    <tbody>
                        <tr>
                            <td>
                                <TooltipHost content="When a step has run to completion." calloutProps={{ directionalHint: DirectionalHint.topCenter }}>
                                    <div style={{ width: "100%", height: "100%" }}>Complete Exection (solid fill)</div>
                                </TooltipHost>
                            </td>
                            <td style={{
                                width: 20,
                                height: 20,
                                backgroundColor: getCellStyle(fakeFailureEntry).bgColor,
                            }}><TooltipHost content="The step has completed with failures." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                            <td style={{
                                width: 20,
                                height: 20,
                                backgroundColor: getCellStyle(fakeWarningEntry).bgColor,
                            }}><TooltipHost content="The step has completed with warnings." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                            <td style={{
                                width: 20,
                                height: 20,
                                backgroundColor: getCellStyle(fakeSuccessEntry).bgColor,
                            }}><TooltipHost content="The step has completed with success." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                        </tr>
                        <tr>
                            <td>
                                <TooltipHost content="When a step cannot execute (dependency failed), is currently executing, or hasn't yet executed." calloutProps={{ directionalHint: DirectionalHint.topCenter }}>
                                    <div style={{ width: "100%", height: "100%" }}>Incomplete Execution (outline)</div>
                                </TooltipHost>
                            </td>
                            <td style={{
                                width: 20,
                                height: 20,
                                backgroundColor: getCellStyle(fakeSkippedEntry).bgColor,
                                boxShadow: getCellAccents(fakeSkippedEntry, fakeSkippedSummaryData).boxShadow,
                            }}><TooltipHost content="The step has not run, and has been skipped due to a dependency failing." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                            <td style={{
                                width: 20,
                                height: 20,
                                backgroundColor: getCellStyle(fakeRunningEntry).bgColor,
                                boxShadow: getCellAccents(fakeRunningEntry, fakeRunningSummaryData).boxShadow,
                            }}><TooltipHost content="The step is currently running." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                            <td style={{
                                width: 20,
                                height: 20,
                                backgroundColor: getCellStyle(fakeReadyEntry).bgColor,
                                boxShadow: getCellAccents(fakeReadyEntry, fakeReadyWatingummaryData).boxShadow,
                            }}><TooltipHost content="The step has yet to run, but is in a ready state or waiting on agent." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                        </tr>
                        <tr>
                            <td>
                                <TooltipHost content="When a step as been aborted." calloutProps={{ directionalHint: DirectionalHint.topCenter }}>
                                    <div style={{ width: "100%", height: "100%" }}>Cancelled Execution (strike-through)</div>
                                </TooltipHost>
                            </td>
                            <td className={getCellClasses(fakeAbortedEntry, fakeAbortedFailureSummaryData).join(" ")}
                                style={{
                                    width: 20,
                                    height: 20,
                                    backgroundColor: getCellStyle(fakeAbortedEntry).bgColor,
                                    boxShadow: getCellAccents(fakeAbortedEntry, fakeAbortedFailureSummaryData).boxShadow,
                                }}><TooltipHost content="The step has been aborted, and other steps in the job have failed." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                            <td className={getCellClasses(fakeAbortedEntry, fakeAbortedWarningSummaryData).join(" ")}
                                style={{
                                    width: 20,
                                    height: 20,
                                    backgroundColor: getCellStyle(fakeAbortedEntry).bgColor,
                                    boxShadow: getCellAccents(fakeAbortedEntry, fakeAbortedWarningSummaryData).boxShadow,
                                }}><TooltipHost content="The step has been aborted, and other steps in the job encountered warnings." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                            <td className={getCellClasses(fakeAbortedEntry, fakeAbortedSuccessSummaryData).join(" ")}
                                style={{
                                    width: 20,
                                    height: 20,
                                    backgroundColor: getCellStyle(fakeAbortedEntry).bgColor,
                                    boxShadow: getCellAccents(fakeAbortedEntry, fakeAbortedSuccessSummaryData).boxShadow,
                                }}><TooltipHost content="The step has been aborted, but all other steps in the job completed with success." ><div style={{ width: "100%", height: "100%" }} /></TooltipHost></td>
                        </tr>
                    </tbody>
                </table>
            </Stack>
        </Stack >)
}

// #endregion -- Legend Component --