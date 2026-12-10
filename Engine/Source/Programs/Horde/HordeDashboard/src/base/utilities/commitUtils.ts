// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

const REVISION_SIGNATURE_REGEX = /^[0-9a-f]{64}$/i;

/**
 * Whether a string is a full revision signature: 64 hex characters, in either case.
 */
export function isRevisionSignature(value: string): boolean {
	return REVISION_SIGNATURE_REGEX.test(value);
}

/**
 * Whether a stream's version control system is Lore. Absent means Perforce: an older server does
 * not send the field. Lore specifically, not just "not Perforce", since vcs is free-form.
 */
export function isLoreVcs(vcs?: string): boolean {
	return vcs?.toLowerCase() === "lore";
}

/**
 * Builds the Lore web client address of a revision: "{repositoryWebUrl}/revision/{hash}", where the
 * repository address is the stream's own. Returns undefined unless both parts are present and the hash
 * is a full signature, so a caller can use the result to decide whether to offer the link at all.
 */
export function getLoreRevisionUrl(repositoryWebUrl?: string, hash?: string): string | undefined {
	if (!repositoryWebUrl || !hash || !REVISION_SIGNATURE_REGEX.test(hash)) {
		return undefined;
	}
	return `${repositoryWebUrl.replace(/\/+$/, "")}/revision/${hash.toLowerCase()}`;
}

/**
 * Canonicalizes a preflight reference for a stream whose commits are content hashes.
 * Signatures are case-insensitive and fold to lowercase; anything else is a branch name, which
 * the server matches case-sensitively and must reach it verbatim.
 */
export function normalizePreflightRef(value: string): string {
	return REVISION_SIGNATURE_REGEX.test(value) ? value.toLowerCase() : value;
}

/**
 * Returns the hash a job was built at, or undefined when the job's commit is a Perforce changelist
 * (numeric name) or absent. GetJobResponse sends the commit as a { name, order } object.
 * Callers use the legacy numeric change for Perforce.
 */
export function getJobCommitHash(commitId?: { name?: string }): string | undefined {
	const name = commitId?.name;
	return name && !/^\d+$/.test(name) ? name : undefined;
}

/**
 * Resolves a preflight display string from the available fields.
 * Prefers preflightCommitId; returns the numeric value if the entire string is digits,
 * otherwise an abbreviated 8-char hash. Falls back to preflightChange for legacy data.
 * Returns undefined if no preflight info is available.
 */
export function getPreflightDisplay(preflightCommitId?: string, preflightChange?: number): string | undefined {
	if (preflightCommitId) {
		return /^\d+$/.test(preflightCommitId) ? preflightCommitId : preflightCommitId.substring(0, 8);
	}
	if (preflightChange && preflightChange > 0) {
		return preflightChange.toString();
	}
	return undefined;
}

/**
 * Returns the numeric CL for a preflight, or undefined if the preflight uses a non-numeric commit ID.
 * Prefers preflightCommitId; falls back to preflightChange for legacy data.
 */
export function getPreflightCL(preflightCommitId?: string, preflightChange?: number): number | undefined {
	if (preflightCommitId) {
		return /^\d+$/.test(preflightCommitId) ? Number(preflightCommitId) : undefined;
	}
	if (preflightChange && preflightChange > 0) {
		return preflightChange;
	}
	return undefined;
}
