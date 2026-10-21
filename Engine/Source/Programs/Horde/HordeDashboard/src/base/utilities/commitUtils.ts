// Copyright Epic Games, Inc. All Rights Reserved.

const REVISION_SIGNATURE_REGEX = /^[0-9a-f]{64}$/i;

/**
 * Whether a string is a full revision signature: 64 hex characters, in either case.
 */
export function isRevisionSignature(value: string): boolean {
	return REVISION_SIGNATURE_REGEX.test(value);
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
