// Copyright Epic Games, Inc. All Rights Reserved.

import { DescribeResult } from '../common/perforce'
import { isSourceTagLine } from './source-tags'
import { FailureKind, SHELF_SUBMIT_KINDS } from './status-types'

// submit_shelf: a person or an automated resolver integrates a blocked change, resolves it and
// shelves the result; RoboMerge checks the shelf against the blockage and submits it as the
// merge. These are the checks that need no Perforce access, so they can be unit tested.

// Every edge takes a submitted shelf unless it has disallowShelfSubmit. Also refused across servers,
// and on an approval-gated edge, where the resolved merge would be shelved for an approval nobody
// can act on (the edge stays blocked).
export function shelfSubmitUnavailable(args: { target: string, disallowed: boolean, approval: boolean, crossServer: boolean }): string | null {
	if (args.disallowed) {
		return `Shelf submit is not allowed on ${args.target}`
	}
	if (args.crossServer) {
		return `Shelf submit is not supported across servers (to ${args.target})`
	}
	if (args.approval) {
		return `Shelf submit is not supported on ${args.target}, which has an approval gate`
	}
	return null
}

// Which blockages a shelf can clear: SHELF_SUBMIT_KINDS (status-types.ts). Whatever the kind, the
// shelf must still integrate everything p4 would (checkUnshelvedShelf), and a submit that fails
// (files still locked, a trigger) leaves the edge blocked. Approvals, filters, disallowed files and
// syntax errors have nothing for a resolver to merge, or are gates a shelf mustn't bypass.
export function checkShelfSubmitBlockage(args: {
	cl: number, target: string, blocked: boolean, blockageCl?: number, conflictKind?: FailureKind
}): string | null {
	if (!args.blocked) {
		return `${args.target} is not blocked, nothing to resolve`
	}
	if (args.blockageCl !== args.cl) {
		return `Requested change CL "${args.cl}" does not match blockage change CL "${args.blockageCl}"`
	}
	if (!args.conflictKind || !SHELF_SUBMIT_KINDS.has(args.conflictKind)) {
		return `CL ${args.cl} to ${args.target} is blocked by ${args.conflictKind ? `a '${args.conflictKind}'` : 'an unrecorded failure'}; a shelf can only resolve ${[...SHELF_SUBMIT_KINDS].map(k => `'${k}'`).join(', ')}`
	}
	return null
}

// A pending changelist with shelved files
export function checkShelfPending(shelf: DescribeResult | null, shelfCl: number): string | null {
	if (!shelf) {
		return `Shelf CL ${shelfCl} does not exist (a shelf made on an edge server must be promoted)`
	}
	if (shelf.status !== 'pending') {
		return `CL ${shelfCl} is not a pending changelist`
	}
	if (shelf.entries.length === 0) {
		return `CL ${shelfCl} has no shelved files`
	}
	return null
}

// The shelf itself, before it is unshelved: pending, has shelved files, every file in the target
// branch. Whether it is a resolve of the blocked CL is checked once unshelved (checkUnshelvedShelf).
export function checkShelfDescription(shelf: DescribeResult | null, shelfCl: number, targetRoot: string): string | null {
	const pendingError = checkShelfPending(shelf, shelfCl)
	if (pendingError || !shelf) {
		return pendingError
	}
	// Case-insensitive, as servers may be. The paths aren't named: the shelf could be anyone's,
	// in a depot the caller can't see.
	const prefix = (targetRoot.endsWith('...') ? targetRoot.slice(0, -3) : targetRoot).toLowerCase()
	const outside = shelf.entries.filter(entry => !entry.depotFile.toLowerCase().startsWith(prefix)).length
	if (outside > 0) {
		return `Shelf CL ${shelfCl} has ${outside} file(s) outside ${targetRoot}`
	}
	return null
}

function actionClass(action: string) {
	if (action === 'add' || action === 'branch' || action === 'move/add' || action === 'import') {
		return 'add'
	}
	if (action === 'delete' || action === 'move/delete' || action === 'purge' || action === 'archive') {
		return 'delete'
	}
	return 'edit'
}

// fstat of a file opened from the shelf
export type UnshelvedFile = { depotFile: string, action: string, haveRev?: number, headRev?: number, headAction?: string }

// The shelf was resolved against the revision it was opened at; a later target revision would be
// overwritten by it. An add is out of date if the file now exists at head.
export function outOfDate(file: UnshelvedFile) {
	if (actionClass(file.action) === 'add') {
		return !!file.headRev && !!file.headAction && actionClass(file.headAction) !== 'delete'
	}
	return !!file.headRev && file.haveRev !== file.headRev
}

const MAX_LISTED_PATHS = 20

// The refusal is persisted in the conflict and DM'd, so a huge merge mustn't list every file
export function listPaths(paths: string[]) {
	return paths.length <= MAX_LISTED_PATHS ? paths.join(', ')
		: `${paths.slice(0, MAX_LISTED_PATHS).join(', ')} and ${paths.length - MAX_LISTED_PATHS} more`
}

// Checks the shelf once it is unshelved into RoboMerge's own changelist. notIntegrated: files a
// preview integrate of the CL would still open, i.e. files the shelf has no integration record
// for (a file the resolution drops still needs one, as a null merge).
// shelvedCount: files in the shelf, so any the workspace view left out (e.g. a path in a different
// case on a case-sensitive server) are noticed rather than silently not submitted.
// submit_shelf_as has no CL to integrate, so passes neither cl nor notIntegrated.
export function checkUnshelvedShelf(args: { cl?: number, shelfCl: number, notIntegrated?: string[], unresolved: string[], files: UnshelvedFile[],
	shelvedCount: number }): string | null {
	const problems: string[] = []
	if (args.files.length < args.shelvedCount) {
		problems.push(`${args.shelvedCount - args.files.length} file(s) in shelf CL ${args.shelfCl} could not be unshelved into the target workspace`)
	}
	if (args.notIntegrated && args.notIntegrated.length > 0) {
		problems.push(`Shelf CL ${args.shelfCl} does not integrate all of CL ${args.cl}; still to integrate (null merge any the resolution drops): ${listPaths(args.notIntegrated)}`)
	}
	if (args.unresolved.length > 0) {
		problems.push(`Shelf CL ${args.shelfCl} has files still to resolve: ${listPaths(args.unresolved)}`)
	}
	const stale = args.files.filter(outOfDate)
		.map(file => actionClass(file.action) === 'add' ? `${file.depotFile} (now exists at #${file.headRev})` : `${file.depotFile} (shelved at #${file.haveRev}, target at #${file.headRev})`)
	if (stale.length > 0) {
		problems.push(`Shelf CL ${args.shelfCl} is out of date, the target has changed since it was shelved: ${listPaths(stale)}`)
	}
	return problems.length > 0 ? problems.join('\n') : null
}

// submit_shelf_as: RoboMerge submits any shelf to the stream its files are in, owned by a named user (for an
// agent fixing a build, with no blockage behind it). Callers need this tag, which a bot-group
// gives, or admin.
export const SHELF_SUBMIT_AS_TAG = 'shelfsubmit'

export function canSubmitShelfAs(tags: Set<string>) {
	return tags.has(SHELF_SUBMIT_AS_TAG) || tags.has('admin')
}

// A Perforce user name, as it goes into the description
export function checkShelfOwnerName(user: string): string | null {
	// no '...', a Perforce wildcard
	return /^(?!.*\.\.)[A-Za-z0-9][\w.-]{0,63}$/.test(user) ? null : `"${user}" is not a valid Perforce user name`
}

// The shelf's description without any RoboMerge tags or source lines it carries, which would
// misattribute the change or make it look like a merge, plus who it is for and who asked.
// #ROBOMERGE: commands are kept, so the change merges on as its description says.
export function shelfAsUserDescription(shelfDescription: string, user: string, requester: string) {
	return `${withoutRoboMergeTags(shelfDescription)}\n#ROBOMERGE-AUTHOR: ${user}\n#ROBOMERGE-SUBMITTED-BY: ${requester}\n`
}

function withoutRoboMergeTags(text: string) {
	return (text || '').split('\n')
		.filter(line => !/^\s*#ROBOMERGE-/i.test(line) && !isSourceTagLine(line))
		.join('\n')
		.trimEnd()
}

// submit_shelf: the shelf's description is the merge's text, in place of the source change's (so a
// resolver can fix text a submit trigger rejected), and RoboMerge adds its tags on top as for any
// merge. Every #ROBOMERGE line goes, commands included: RoboMerge adds them again from the source
// change. Null if nothing is left, and the source change's text is used.
export function shelfAsMergeDescription(shelfDescription: string): string | null {
	const text = (shelfDescription || '').replace(/\r\n/g, '\n').split('\n')
		.filter(line => !/^\s*#ROBOMERGE/i.test(line) && !isSourceTagLine(line))
		.join('\n')
		.trim()
	return text || null
}
