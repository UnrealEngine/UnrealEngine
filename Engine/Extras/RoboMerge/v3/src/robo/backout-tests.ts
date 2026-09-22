// Copyright Epic Games, Inc. All Rights Reserved.

// Unit tests for the pure backout helpers. The live mechanics (undo +
// convert-to-edit + submit against real Perforce) are covered by the functional
// test; here we cover description generation, the safety classification, the
// convert-to-edit action partition, and the origin-resolution walk (driven by a
// small PerforceContext stub).

import { ContextualLogger } from '../common/logger'
import { DescribeResult, OpenedFileRecord, PerforceContext } from '../common/perforce'
import { detectBackout } from './targets'
import {
	classifyBackoutSafety, generateBackoutDescription, isLockedBinary, isVersionFile,
	partitionForConvertToEdit, resolveOriginalSubmit, toClientWarnings, verifyBackout
} from './backout'
import { backoutDisabledReason } from './backout-policy'
import { RoboArgs } from './roboargs'
import { DEFAULT_SOURCE_TAGS, resetSourceTags } from './source-tags'

const colors = require('colors')
colors.enable()
colors.setTheme(require('colors/themes/generic-logging.js'))

function makeDescribe(opts: Partial<DescribeResult>): DescribeResult {
	return {
		user: opts.user || 'someone',
		status: opts.status || 'submitted',
		description: opts.description || '',
		path: opts.path || '//depot/stream/...',
		entries: opts.entries || [],
		date: null
	}
}

export async function runTests(parentLogger: ContextualLogger) {
	const logger = parentLogger.createChild('Backout')

	let fails = 0
	let assertions = 0
	let testName = ''
	const assert = (cond: boolean, msg: string, details: string[] = []) => {
		if (!cond) {
			logger.error(`"${testName}" failed: ${colors.error(msg)}` +
				(details || []).map(s => `\t${s}\n`).join(''))
			++fails
		}
		++assertions
	}

	// Backout follows whatever tags are configured, so give it the sourceTags arg default.
	const savedArgs = RoboArgs.args
	RoboArgs.Init({
		vault: '/nonexistent-vault-for-tests',
		sourceTags: JSON.stringify(DEFAULT_SOURCE_TAGS)
	})
	resetSourceTags()

	// ---------------- generateBackoutDescription ----------------

	;(() => {
		testName = 'generateBackoutDescription: marker round-trips through detectBackout'
		const desc = generateBackoutDescription(123456, 'Fix the thing\n#lockdown\n#ROBOMERGE-OWNER: olduser', 'alice', 'bob')
		const detected = detectBackout(desc)
		assert(detected.isBackout && detected.sourceCl === 123456,
			'marker not detected or wrong source CL', [JSON.stringify(detected), desc])
	})()

	;(() => {
		testName = 'generateBackoutDescription: reconsider-style owner/author/fyi tags'
		// args: (cl, desc, author, requester)
		const desc = generateBackoutDescription(555, 'original', 'alice', 'bob')
		assert(desc.includes('#ROBOMERGE-OWNER: bob'), 'owner should be the requester (bob)', [desc])
		assert(desc.includes('#ROBOMERGE-AUTHOR: alice'), 'author tag should be the original author (alice)', [desc])
		assert(desc.includes('#fyi alice'), 'author (alice) should be on the #fyi line', [desc])
	})()

	;(() => {
		testName = 'generateBackoutDescription: strips lockdown/owner/source tags from carried desc'
		const desc = generateBackoutDescription(1, 'work\n#lockdown\n#Synced-CL 5\n#ROBOMERGE-SOURCE: CL 2\nmore', 'alice', 'bob')
		assert(!desc.includes('#lockdown'), 'did not strip #lockdown', [desc])
		assert(!desc.includes('#Synced-CL'), 'did not strip #Synced-CL', [desc])
		// the only ROBOMERGE-SOURCE should be gone (owner line is ROBOMERGE-OWNER)
		assert(!desc.includes('#ROBOMERGE-SOURCE'), 'did not strip carried #ROBOMERGE-SOURCE', [desc])
		assert(desc.includes('work') && desc.includes('more'), 'dropped real description lines', [desc])
	})()

	;(() => {
		testName = 'generateBackoutDescription: strips every configured source tag'
		// Left in, they name the backed-out change's source as the backout's own source.
		const desc = generateBackoutDescription(
			1, 'work\nMerge-CL: 40\n#p4v-cherrypick 41\n#ushell-cherrypick of 42 by bob\nmore', 'alice', 'bob')
		assert(!desc.includes('Merge-CL:'), 'did not strip carried Merge-CL', [desc])
		assert(!desc.includes('#p4v-cherrypick'), 'did not strip carried #p4v-cherrypick', [desc])
		assert(!desc.includes('#ushell-cherrypick'), 'did not strip carried #ushell-cherrypick', [desc])
		assert(desc.includes('work') && desc.includes('more'), 'dropped real description lines', [desc])
	})()

	// ---------------- isVersionFile / isLockedBinary ----------------

	;(() => {
		testName = 'isVersionFile'
		assert(isVersionFile('//depot/Foo/ObjectVersion.h'), 'ObjectVersion.h not matched')
		assert(isVersionFile('//depot/Foo/CustomVersions.inl'), 'CustomVersions.inl not matched')
		assert(!isVersionFile('//depot/Foo/Versionless.cpp'), 'false positive on Versionless.cpp')
	})()

	;(() => {
		testName = 'isLockedBinary'
		assert(isLockedBinary('binary+l'), 'binary+l not matched')
		assert(isLockedBinary('binary+xl'), 'binary+xl not matched')
		assert(!isLockedBinary('binary'), 'plain binary should not match')
		assert(!isLockedBinary('text'), 'text should not match')
	})()

	// ---------------- classifyBackoutSafety ----------------

	;(() => {
		testName = 'classifyBackoutSafety: backout-of-backout blocks'
		const w = classifyBackoutSafety(makeDescribe({ description: '[Backout] - CL999\nstuff' }), new Map())
		const block = w.find(x => x.kind === 'backout-of-backout')
		assert(!!block && block.severity === 'block', 'backout-of-backout not a block', [JSON.stringify(w)])
	})()

	;(() => {
		testName = 'classifyBackoutSafety: non-original warns'
		const w = classifyBackoutSafety(makeDescribe({ description: 'merge\n#ROBOMERGE-SOURCE: CL 12' }), new Map())
		const warn = w.find(x => x.kind === 'not-original')
		assert(!!warn && warn.severity === 'warning', 'not-original not a warning', [JSON.stringify(w)])
	})()

	;(() => {
		testName = 'classifyBackoutSafety: a configured tag also marks a change as not original'
		for (const line of ['Merge-CL: 40', '#p4v-cherrypick 40', '#ushell-cherrypick of 40 by bob']) {
			const w = classifyBackoutSafety(makeDescribe({ description: `work\n${line}` }), new Map())
			const warn = w.find(x => x.kind === 'not-original')
			assert(!!warn && warn.severity === 'warning', `${line} not flagged as not-original`, [JSON.stringify(w)])
		}
	})()

	;(() => {
		testName = 'classifyBackoutSafety: version file warns'
		const w = classifyBackoutSafety(makeDescribe({
			entries: [{ depotFile: '//depot/s/ObjectVersion.h', action: 'edit', rev: 3, type: 'text' }]
		}), new Map())
		const warn = w.find(x => x.kind === 'version-file')
		assert(!!warn && warn.severity === 'warning', 'version-file not a warning', [JSON.stringify(w)])
	})()

	;(() => {
		testName = 'classifyBackoutSafety: locked binary not at head blocks'
		const describe = makeDescribe({
			entries: [{ depotFile: '//depot/s/art.uasset', action: 'edit', rev: 4, type: 'binary+l' }]
		})
		const headMap = new Map([['//depot/s/art.uasset', 7]])
		const w = classifyBackoutSafety(describe, headMap)
		const block = w.find(x => x.kind === 'binary-not-at-head')
		assert(!!block && block.severity === 'block', 'binary-not-at-head not a block', [JSON.stringify(w)])
	})()

	;(() => {
		testName = 'classifyBackoutSafety: locked binary at head does not block'
		const describe = makeDescribe({
			entries: [{ depotFile: '//depot/s/art.uasset', action: 'edit', rev: 7, type: 'binary+l' }]
		})
		const headMap = new Map([['//depot/s/art.uasset', 7]])
		const w = classifyBackoutSafety(describe, headMap)
		assert(!w.some(x => x.kind === 'binary-not-at-head'), 'should not block when at head', [JSON.stringify(w)])
	})()

	;(() => {
		testName = 'classifyBackoutSafety: unknown binary head revision warns (not block)'
		const describe = makeDescribe({
			entries: [{ depotFile: '//depot/s/art.uasset', action: 'edit', rev: 4, type: 'binary+l' }]
		})
		// empty head map => head revision unknown
		const w = classifyBackoutSafety(describe, new Map())
		assert(!w.some(x => x.severity === 'block'), 'unknown head should not hard-block', [JSON.stringify(w)])
		const warn = w.find(x => x.kind === 'binary-head-unknown')
		assert(!!warn && warn.severity === 'warning', 'expected binary-head-unknown warning', [JSON.stringify(w)])
	})()

	;(() => {
		testName = 'classifyBackoutSafety: binaryChecked=false skips per-binary checks'
		const describe = makeDescribe({
			entries: [{ depotFile: '//depot/s/art.uasset', action: 'edit', rev: 4, type: 'binary+l' }]
		})
		const w = classifyBackoutSafety(describe, new Map(), false)
		assert(!w.some(x => x.kind === 'binary-not-at-head' || x.kind === 'binary-head-unknown'),
			'should not emit per-binary warnings when binaryChecked=false', [JSON.stringify(w)])
	})()

	// ---------------- partitionForConvertToEdit ----------------

	;(() => {
		testName = 'partitionForConvertToEdit: action mapping'
		const opened = [
			{ action: 'edit' }, { action: 'integrate' }, { action: 'add' }, { action: 'branch' },
			{ action: 'delete' }, { action: 'move/add' }, { action: 'move/delete' }, { action: 'purge' }
		] as OpenedFileRecord[]
		const p = partitionForConvertToEdit(opened)
		assert(p.edits.length === 2, 'edits should include edit+integrate', [JSON.stringify(p)])
		assert(p.adds.length === 2, 'adds should include add+branch', [JSON.stringify(p)])
		assert(p.deletes.length === 1, 'deletes should include delete', [JSON.stringify(p)])
		assert(p.moveAdds.length === 1, 'moveAdds wrong', [JSON.stringify(p)])
		assert(p.moveDeletes.length === 1, 'moveDeletes wrong', [JSON.stringify(p)])
		assert(p.unknown.length === 1, 'purge should be unknown', [JSON.stringify(p)])
	})()

	// ---------------- backoutDisabledReason (policy) ----------------

	;(() => {
		testName = 'backoutDisabledReason: bot flag wins, then node flag, else allowed'
		const mk = (botEnable: any, nodeEnable: any) => [{
			branchGraph: {
				botname: 'TestBot',
				config: { enableBackout: botEnable },
				branches: [{ stream: '//Test/Main', name: 'Main', config: { enableBackout: nodeEnable } }]
			}
		}] as any
		let r = backoutDisabledReason(mk(false, true), '//Test/Main')
		assert(!!r && r.indexOf('TestBot') >= 0, 'bot-level disable should win', [String(r)])
		r = backoutDisabledReason(mk(true, false), '//test/main') // case-insensitive match
		assert(!!r && r.indexOf('Main') >= 0, 'node-level disable should report the node', [String(r)])
		assert(backoutDisabledReason(mk(true, true), '//Test/Main') === null, 'both enabled -> allowed', [])
		assert(backoutDisabledReason(mk(false, false), '//Other/Main') === null, 'unknown stream -> allowed', [])
		assert(backoutDisabledReason(mk(undefined, undefined), '//Test/Main') === null, 'unset flags default to allowed', [])
	})()

	// ---------------- toClientWarnings ----------------

	;(() => {
		testName = 'toClientWarnings: aggregates per-file kinds and strips depot paths'
		const raw = [
			{ kind: 'binary-not-at-head', severity: 'block', message: 'x', depotFile: '//d/a.uasset' },
			{ kind: 'binary-not-at-head', severity: 'block', message: 'y', depotFile: '//d/b.uasset' },
			{ kind: 'version-file', severity: 'warning', message: 'z', depotFile: '//d/ObjectVersion.h' },
			{ kind: 'not-original', severity: 'warning', message: 'origin warning' }
		] as any
		const client = toClientWarnings(raw)
		// no depot paths leak
		assert(client.every(w => !('depotFile' in w) || w.depotFile === undefined),
			'client warnings must not carry depot paths', [JSON.stringify(client)])
		// the two binary warnings collapse into one
		const bin = client.filter(w => w.kind === 'binary-not-at-head')
		assert(bin.length === 1 && bin[0].message.indexOf('2') >= 0,
			'binary warnings should collapse to one with a count of 2', [JSON.stringify(client)])
		// not-original passes through unchanged
		assert(client.some(w => w.kind === 'not-original'), 'not-original should pass through', [JSON.stringify(client)])
	})()

	// ---------------- resolveOriginalSubmit ----------------

	const stubP4 = (descByCl: { [cl: number]: string }): PerforceContext => ({
		describe: async (cl: number) => makeDescribe({ description: descByCl[cl] || '' })
	} as unknown as PerforceContext)

	{
		testName = 'resolveOriginalSubmit: walks ROBOMERGE-SOURCE chain'
		const p4 = stubP4({
			300: 'integrate\n#ROBOMERGE-SOURCE: CL 200 via foo',
			200: 'integrate\n#ROBOMERGE-SOURCE: CL 100 via bar',
			100: 'original change, no source tag'
		})
		const r = await resolveOriginalSubmit(p4, 300, logger)
		assert(r.originalCl === 100 && !r.isOriginal, 'did not resolve to 100', [JSON.stringify(r)])
		assert(r.chain.length === 3 && r.chain[0] === 300 && r.chain[2] === 100, 'chain wrong', [JSON.stringify(r)])
	}

	{
		testName = 'resolveOriginalSubmit: original CL reports isOriginal'
		const p4 = stubP4({ 100: 'original change, no source tag' })
		const r = await resolveOriginalSubmit(p4, 100, logger)
		assert(r.originalCl === 100 && r.isOriginal, 'should be original', [JSON.stringify(r)])
	}

	{
		testName = 'resolveOriginalSubmit: Merge-CL form'
		const p4 = stubP4({ 50: 'manual\nMerge-CL: 40\n', 40: 'origin' })
		const r = await resolveOriginalSubmit(p4, 50, logger)
		assert(r.originalCl === 40 && !r.isOriginal, 'did not follow Merge-CL', [JSON.stringify(r)])
	}

	{
		testName = 'resolveOriginalSubmit: a tag has to start its own line'
		const p4 = stubP4({ 50: 'fixed the thing (see Merge-CL: 40)', 40: 'origin' })
		const r = await resolveOriginalSubmit(p4, 50, logger)
		assert(r.originalCl === 50 && r.isOriginal, 'followed a mid-line mention', [JSON.stringify(r)])
	}

	{
		testName = 'resolveOriginalSubmit: an indented tag line still counts'
		const p4 = stubP4({ 50: 'manual\n\tMerge-CL:40\n', 40: 'origin' })
		const r = await resolveOriginalSubmit(p4, 50, logger)
		assert(r.originalCl === 40 && !r.isOriginal, 'did not follow an indented tag', [JSON.stringify(r)])
	}

	{
		testName = 'resolveOriginalSubmit: a bare number is not a source'
		// A backout names the CL it reverses; that is not where the backout came from.
		const p4 = stubP4({ 50: 'Back out 40\n#jira none', 40: 'origin' })
		const r = await resolveOriginalSubmit(p4, 50, logger)
		assert(r.originalCl === 50 && r.isOriginal, 'treated a backed-out CL as the source', [JSON.stringify(r)])
	}

	{
		testName = 'resolveOriginalSubmit: does not redirect a cherry-pick to its origin'
		// The page turns a non-original result into "back out the original instead", which only
		// holds when the merge propagates. Nothing propagates a cherry-pick, so backing out its
		// origin would leave the change on this stream.
		for (const line of ['#p4v-cherrypick 40', '#ushell-cherrypick of 40 by user123']) {
			const p4 = stubP4({ 50: `work\n${line}`, 40: 'origin' })
			const r = await resolveOriginalSubmit(p4, 50, logger)
			assert(r.originalCl === 50 && r.isOriginal, `redirected a cherry-pick (${line})`, [JSON.stringify(r)])
		}
	}

	{
		testName = 'resolveOriginalSubmit: a carried cherry-pick does not divert the walk'
		// A cherry-picked change that robomerge merged onward carries both tags.
		const p4 = stubP4({
			50: 'work\n#p4v-cherrypick 99\n#ROBOMERGE-SOURCE: CL 40 in //D/A/...',
			40: 'origin'
		})
		const r = await resolveOriginalSubmit(p4, 50, logger)
		assert(r.originalCl === 40 && !r.isOriginal, 'followed the carried cherry-pick', [JSON.stringify(r)])
	}

	// ---------------- opened(): cross-server (-x) for edge checkouts ----------------

	{
		testName = 'opened: exclusive batch check on a multi-server env uses a single -x query'
		// -x lists exclusive (+l) opens across all servers (commit + every edge), and
		// every record it returns is exclusive by definition -- no type field, no filter.
		const captured: string[][] = []
		const fakeThis: any = {
			multiServerEnvironment: true,
			execAndParse: async (_ws: any, args: string[]) => {
				captured.push(args)
				return [{ depotFile: '//depot/s/edge.uasset', user: 'u1', client: 'edge_ws' }]
			}
		}
		const res = await PerforceContext.prototype.opened.call(fakeThis, null, ['//depot/s/edge.uasset'], true) as any[]
		assert(captured.length === 1 && captured[0].includes('-x') && !captured[0].includes('-a'),
			'multi-server exclusive check should be a single -x query', [JSON.stringify(captured)])
		assert(res.length === 1, 'multi-server -x results are returned as-is', [JSON.stringify(res)])
	}

	{
		testName = 'opened: exclusive batch check on a single-server env filters -a results to +l'
		// -x reports nothing on a single server, so list all opens (-a, which carries the
		// filetype) and keep only the exclusive-open (+l) ones.
		const captured: string[][] = []
		const fakeThis: any = {
			multiServerEnvironment: false,
			execAndParse: async (_ws: any, args: string[]) => {
				captured.push(args)
				return [
					{ depotFile: '//depot/s/locked.uasset', user: 'u1', client: 'ws', type: 'binary+l' },
					{ depotFile: '//depot/s/text-lock.txt', user: 'u2', client: 'ws', type: 'text+kl' },
					{ depotFile: '//depot/s/plain.txt', user: 'u3', client: 'ws', type: 'text' },
					{ depotFile: '//depot/s/link', user: 'u4', client: 'ws', type: 'symlink' }
				]
			}
		}
		const res = await PerforceContext.prototype.opened.call(fakeThis, null,
			['//depot/s/locked.uasset', '//depot/s/text-lock.txt', '//depot/s/plain.txt', '//depot/s/link'], true) as any[]
		assert(captured.length === 1 && captured[0].includes('-a') && !captured[0].includes('-x'),
			'single-server exclusive check should be a single -a query', [JSON.stringify(captured)])
		const depotFiles = res.map(r => r.depotFile).sort()
		assert(res.length === 2, 'only the two +l files should remain', [JSON.stringify(res)])
		assert(depotFiles.includes('//depot/s/locked.uasset') && depotFiles.includes('//depot/s/text-lock.txt'),
			'both binary+l and text+kl are exclusive opens', [JSON.stringify(depotFiles)])
		assert(!depotFiles.includes('//depot/s/link'),
			'symlink base type contains an l but is not exclusive; must not be kept', [JSON.stringify(depotFiles)])
	}

	// ---------------- verifyBackout: surfaces edge-server checkouts ----------------

	{
		testName = 'verifyBackout: reports a file exclusively opened on an edge server'
		// Model a commit-edge server: the file is checked out on an edge server, so
		// it is only visible to the cross-server (-x) opened check. A plain -a check
		// (exclusive not requested) returns nothing, so verify would wrongly call it
		// safe and execute would later hit the "can't open exclusive file" exception.
		const openedByEdge = { depotFile: '//depot/s/a.txt', user: 'someone', client: 'someone_edge_ws' }
		const p4: PerforceContext = {
			describe: async () => makeDescribe({
				entries: [{ depotFile: '//depot/s/a.txt', action: 'edit', rev: 2, type: 'text' }]
			}),
			getStreamName: async () => '//depot/s',
			fstat: async () => [],
			swarmURL: undefined,
			multiServerEnvironment: true,
			opened: async (_ws: any, arg: any, exclusive?: boolean) => {
				if (Array.isArray(arg) && exclusive) {
					return [openedByEdge]
				}
				return []
			}
		} as unknown as PerforceContext

		const result = await verifyBackout(p4, 4242, logger)
		assert(result.openedElsewhere.length === 1,
			'edge-server checkout should be surfaced in openedElsewhere', [JSON.stringify(result.openedElsewhere)])
		assert(result.warnings.some(w => w.kind === 'opened-elsewhere'),
			'expected an opened-elsewhere warning', [JSON.stringify(result.warnings)])
	}

	if (savedArgs) {
		RoboArgs.Init(savedArgs)
	}
	resetSourceTags()

	if (fails === 0) {
		logger.info(`Backout unit tests passed (${assertions} assertions)`)
	}
	else {
		logger.error(`Backout unit tests: ${fails} failure(s) out of ${assertions} assertions`)
	}
	return fails
}
