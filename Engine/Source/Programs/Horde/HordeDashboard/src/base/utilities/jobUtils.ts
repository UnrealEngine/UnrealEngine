// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { GetJobResponse, GetThinUserInfoResponse } from "../../backend/Api";

type JobStarter = Pick<GetJobResponse, "startedByUserInfo" | "startedViaUserInfo">;

/**
 * Identifies a service account that started a job on behalf of a user. Its login is the "prefix:subject" that an
 * administrator lists as a member of a role. Its name is supplied by the account's own token, so the name is only used
 * when the server sends no login.
 */
function getServiceAccountText(user: GetThinUserInfoResponse): string {
    return user.login || user.name;
}

/**
 * Escapes text for the Markdown component, so that punctuation in a name or a login is shown as written rather than
 * read as formatting, a link or HTML. The colon is escaped because the parser turns a bare URL into a link, and the
 * equals sign because a pair of them marks highlighted text. A name is one line of text: a line break or a tab in one
 * becomes a space, since a line break can start a new paragraph or a heading.
 */
export function escapeMarkdown(text: string): string {
    return text
        .replace(/[\r\n\t\u2028\u2029]+/g, " ")
        .replace(/&/g, "&amp;")
        .replace(/</g, "&lt;")
        .replace(/>/g, "&gt;")
        .replace(/([\\`*_{}[\]()#+\-.!|~:=])/g, "\\$1");
}

/**
 * Describes who started a job, for plain text: the user's name, followed by the service account when one started the
 * job on that user's behalf, or "scheduler" for a job with no starting user.
 */
export function getJobStartedByText(job: JobStarter): string {

    if (!job.startedByUserInfo) {
        return "scheduler";
    }

    if (job.startedViaUserInfo) {
        return `${job.startedByUserInfo.name} via ${getServiceAccountText(job.startedViaUserInfo)}`;
    }

    return job.startedByUserInfo.name;
}

/**
 * The same description as getJobStartedByText, for text that is rendered as Markdown.
 */
export function getJobStartedByMarkdown(job: JobStarter): string {

    if (!job.startedByUserInfo) {
        return "scheduler";
    }

    const name = escapeMarkdown(job.startedByUserInfo.name);
    if (job.startedViaUserInfo) {
        return `${name} via ${escapeMarkdown(getServiceAccountText(job.startedViaUserInfo))}`;
    }

    return name;
}
