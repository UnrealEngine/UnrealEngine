import backend from "horde/backend";
import { RequestCancellationManager } from "horde/backend/RequestCancellationManager";

let epicSandboxCancellationManager: RequestCancellationManager = new RequestCancellationManager();

// #region -- Analytics Response Types --

export type JobSummary = {
    streamId: string,
    jobId: string,
    templateId: string
    passRatio: number,
    passWithWarningRatio: number,
    failureRatio: number,
    warningRatio: number,
    stepWarningCount: number,
    stepFailureCount: number,
    stepPassCount: number,
    jobWallTime: number,
    jobStepTotalTime: number
}

// #endregion -- Analytics Response Types --

// #region -- Analytics Request APIs --

/**
 * Obtains the most recent job summaries.
 * @returns A list of job summaries.
 * @remark This is a temporary API endpoint that is working with relatively raw data.
 */
export async function getJobSummaries(): Promise<JobSummary[]> {
    return new Promise<JobSummary[]>((resolve, reject) => {
        backend.fetch.get(`/api/v1/buildhealth/analytics/jobsummary`).then((response) => {
            let data = response.data as any;
            const results: JobSummary[] = data.map((x) => ({
                streamId: x["streamId"],
                jobId: x["jobId"],
                templateId: x["templateId"],
                commitId: x["commitId"],
                codeCommitId: x["codeCommitId"],
                createTimeUtc: x["createTimeUtc"],
                finishTimeUtc: x["finishTimeUtc"],
                jobWallTime: x["jobWallTime"],
                jobStepTotalTime: x["jobStepsTotalTime"],
                passRatio: x["passRatio"],
                passWithWarningRatio: x["passWithWarningRatio"],
                failureRatio: x["failureRatio"],
                warningRatio: x["warningRatio"],
                stepWarningCount: x["stepWarningCount"],
                stepFailureCount: x["stepFailureCount"],
                stepPassCount: x["stepPassCount"],
            }));
            resolve(results);
        }).catch(reason => {
            reject(reason);
        });
    })
}

// #endregion -- Analytics Request APIs --
