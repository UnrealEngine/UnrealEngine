// Copyright Epic Games, Inc. All Rights Reserved.

// Masks the paths in log lines that the viewer is not meant to see.
//
// Layer 1 (this file, no I/O): a depot path survives only if it falls under the root of a
// branch the viewer can see. Everything else, including client-syntax paths (//ws/...)
// and paths above a branch root, is replaced. Local paths inside a robomerge workspace
// keep the workspace name and lose the rest.
// Layer 2 (optional gate, see log-protects.ts): a path that passed layer 1 must also be
// readable by the viewer's own Perforce account.
//
// Known limits: an unquoted path containing a space or an apostrophe is only masked up to
// that character, and a path outside any workspace or depot syntax is not recognised. Admins can read the
// unmasked output through /api/logs/raw.

import { scrubStdin } from '../common/log-store'

export const HIDDEN_PATH = '[hidden path]'

export interface AllowedRoot {
	// Lowercase, without the trailing /...
	prefix: string
	serverID?: string
}

// Resolves whether the viewer's Perforce account may see a path under a root.
export type PathGate = (serverID: string | undefined, path: string) => Promise<boolean>

export interface RedactableLine {
	message: string
	// The bot whose log the line is in; absent for the server log.
	bot?: string
}

// The roots a line may be matched against: its own bot's, or every visible root for a line
// with no bot.
export type RootsFor = (bot: string | undefined) => AllowedRoot[]

export type Redactor = <T extends RedactableLine>(lines: T[]) => Promise<T[]>

// A depot or client path: // up to whitespace or a quote, or everything between a pair of quotes
// (so a quoted path may contain spaces). The // of a URL is not one.
const DEPOT_PATH = /(?<=["'`])\/\/[^"'`\n]+(?=["'`])|(?<!\bhttps?:|\bwss?:)\/\/[^\s"'`<>|]+/gi

// Local path inside a robomerge workspace (see getRootDirectoryForBranch).
const WORKSPACE_PATH = /(?<![\w.\-/\\])((?:\/src\/|[A-Za-z]:[\\/]+ROBO[\\/]+)[^\s\\/"'`]+)[\\/]+[^\s"'`<>|]+/gi

const CONCURRENT_GATE_CALLS = 8

// What may follow a path's file part: #rev, @change, @date, #head and the like. Anything else
// (a label, a client name, a smuggled ../) hides the whole path.
const SAFE_SUFFIX = /^(?:[#@][=<>]?\d*|#(?:head|have|none)|@now|@\d{4}\/\d\d\/\d\d(?::\d\d:\d\d:\d\d)?|,)*$/i

// JSON escapes a slash as backslash-slash or backslash-u002f, which would hide a path from DEPOT_PATH.
function unescapeSlashes(text: string): string {
	return text.replace(/\\+\/|\\+u002f/gi, '/')
}

export function toRoot(rootPath: string, serverID?: string): AllowedRoot | null {
	const prefix = rootPath.replace(/\/\.\.\.$/, '').replace(/\/+$/, '').toLowerCase()
	return prefix.startsWith('//') && prefix.length > 2 ? { prefix, serverID } : null
}

// Split a matched token into the path and any sentence punctuation that trailed it.
// A JSON-escaped line break (backslash, n) counts as punctuation.
function splitTrailing(token: string): [string, string] {
	if (token.endsWith('/...')) {
		return [token, '']
	}
	let end = token.length
	for (;;) {
		if (end >= 2 && token[end - 2] === '\\' && 'nrt'.includes(token[end - 1])) {
			end -= 2
		}
		else if (end > 0 && '.,;:)]}!?'.includes(token[end - 1])) {
			--end
		}
		else {
			break
		}
	}
	return [token.slice(0, end), token.slice(end)]
}

// A token can hold several paths run together (a,//b or a@//b); each // starts a new one.
function splitPaths(token: string): string[] {
	return token.split(/(?=\/\/)/)
}

// The part of a path that names files: without a #rev, @change or @label suffix.
function filePart(path: string): string {
	return path.replace(/[#@].*$/, '')
}

function hasParentSegment(path: string): boolean {
	const decoded = path.replace(/%([0-9a-f]{2})/gi, (_m, hex) => String.fromCharCode(parseInt(hex, 16)))
	return /(^|[\/\\])\.\.([\/\\]|$)/.test(decoded)
}

// The longest root the path is under on each server that has one. A line does not say which
// server a path is on, so the path must pass on every one of them.
export function rootsFor(path: string, roots: AllowedRoot[]): AllowedRoot[] {
	const lower = filePart(path).toLowerCase()
	if (!SAFE_SUFFIX.test(path.slice(filePart(path).length)) || hasParentSegment(lower) || hasWildcard(lower)) {
		return []
	}
	const best = new Map<string, AllowedRoot>()
	for (const root of roots) {
		if (lower !== root.prefix && !lower.startsWith(root.prefix + '/')) {
			continue
		}
		const server = root.serverID || ''
		const current = best.get(server)
		if (!current || root.prefix.length > current.prefix.length) {
			best.set(server, root)
		}
	}
	return [...best.values()]
}

// protects -M answers for the most open match of a pattern, so only a trailing /... is judged.
// View-mapping placeholders (%%1) are allowed: branch views log them and they name nothing.
function hasWildcard(lower: string): boolean {
	const body = lower.endsWith('/...') ? lower.slice(0, -4) : lower
	return body.includes('*') || body.includes('...')
}

export function findPaths(text: string): string[] {
	const found: string[] = []
	for (const m of unescapeSlashes(text).matchAll(DEPOT_PATH)) {
		for (const piece of splitPaths(m[0])) {
			if (piece.startsWith('//')) {
				found.push(splitTrailing(piece)[0])
			}
		}
	}
	return found
}

function hasContent(text: string): boolean {
	return /[A-Za-z0-9]/.test(text.split(HIDDEN_PATH).join(''))
}

// Keeps the case: layer 1 ignores it, but Perforce protections may not.
function verdictKey(path: string): string {
	return path
}

function maskLine(line: string, allowed: Map<string, boolean>): { text: string, masked: number } {
	let masked = 0
	let text = line.replace(DEPOT_PATH, token => splitPaths(token).map(piece => {
		if (!piece.startsWith('//')) {
			return piece
		}
		const [path, trailing] = splitTrailing(piece)
		if (allowed.get(verdictKey(path))) {
			return piece
		}
		++masked
		return HIDDEN_PATH + trailing
	}).join(''))
	text = text.replace(WORKSPACE_PATH, (_all, workspace) => {
		++masked
		return `${workspace}/${HIDDEN_PATH}`
	})
	return { text, masked }
}

// Null when nothing worth showing is left.
export function redactMessage(message: string, allowed: Map<string, boolean>): string | null {
	if (message.startsWith('-> Writing to p4 stdin:')) {
		return null
	}
	// The store already does this; repeating it keeps the redactor safe on its own.
	message = unescapeSlashes(scrubStdin(message))

	const out: string[] = []
	let withContent = 0
	let droppedRun = 0
	let droppedTotal = 0
	const flushDropped = () => {
		if (droppedRun > 0) {
			out.push(droppedRun === 1 ? '[line hidden]' : `[${droppedRun} lines hidden]`)
			droppedRun = 0
		}
	}
	for (const line of message.split('\n')) {
		const { text, masked } = maskLine(line, allowed)
		if (masked > 0 && !hasContent(text)) {
			++droppedRun
			++droppedTotal
			continue
		}
		flushDropped()
		out.push(text)
		if (hasContent(text)) {
			++withContent
		}
	}
	if (droppedTotal > 0 && withContent === 0) {
		return null
	}
	flushDropped()
	return out.join('\n')
}

async function forEachLimited<T>(items: T[], limit: number, work: (item: T) => Promise<void>) {
	let next = 0
	const worker = async () => {
		while (next < items.length) {
			await work(items[next++])
		}
	}
	await Promise.all(Array.from({ length: Math.min(limit, items.length) }, worker))
}

export function makeRedactor(rootsOf: RootsFor, gate?: PathGate): Redactor {
	return async <T extends RedactableLine>(lines: T[]): Promise<T[]> => {
		// One set of verdicts per bot: the same path can be judged on different servers.
		const verdicts = new Map<string, Map<string, boolean>>()
		const verdictsFor = (bot: string | undefined) => {
			const botKey = bot === undefined ? '' : `bot:${bot.toLowerCase()}`
			let found = verdicts.get(botKey)
			if (!found) {
				found = new Map<string, boolean>()
				verdicts.set(botKey, found)
			}
			return found
		}
		const needGate: { allowed: Map<string, boolean>, key: string, path: string, roots: AllowedRoot[] }[] = []
		for (const line of lines) {
			const allowed = verdictsFor(line.bot)
			for (const path of findPaths(line.message)) {
				const key = verdictKey(path)
				if (allowed.has(key)) {
					continue
				}
				const roots = rootsFor(path, rootsOf(line.bot))
				allowed.set(key, roots.length > 0 && !gate)
				if (roots.length > 0 && gate) {
					needGate.push({ allowed, key, path: filePart(path), roots })
				}
			}
		}
		if (gate && needGate.length > 0) {
			await forEachLimited(needGate, CONCURRENT_GATE_CALLS, async item => {
				let ok = true
				for (const root of item.roots) {
					try {
						ok = await gate(root.serverID, item.path)
					}
					catch {
						ok = false
					}
					if (!ok) {
						break
					}
				}
				item.allowed.set(item.key, ok)
			})
		}

		const out: T[] = []
		for (const line of lines) {
			const message = redactMessage(line.message, verdictsFor(line.bot))
			if (message !== null) {
				out.push(message === line.message ? line : { ...line, message })
			}
		}
		return out
	}
}
