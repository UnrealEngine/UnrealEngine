// Copyright Epic Games, Inc. All Rights Reserved.
import { ContextualLogger } from '../common/logger'
import { cleanBinaryMerges, copiedAsPlanned, copyCandidates, DigestRecord, digestPaths, PreviewRecord } from './copy-binaries'

export async function runTests(parentLogger: ContextualLogger): Promise<number> {
	const logger = parentLogger.createChild('CopyBinaries')
	let fails = 0
	let assertions = 0
	const assert = (cond: boolean, msg: string) => {
		++assertions
		if (!cond) {
			logger.error(`FAILED: ${msg}`)
			++fails
		}
	}

	// as integrate -n -Ob -Or -ztag -Mj reports a file needing a content resolve
	const preview = (name: string, extra?: Partial<PreviewRecord>): PreviewRecord => ({
		action: 'integrate', depotFile: `//D/Dev/${name}`, fromFile: `//D/Main/${name}`, baseName: `//D/Main/${name}`,
		baseRev: '1', startFromRev: '1', endFromRev: '2', workRev: '3', resolveType0: 'content', ...extra
	})
	// yours, base and theirs digests of a file previewed as above
	const digests = (name: string, yours: string, base: string, theirs: string, type = 'binary'): DigestRecord[] => [
		{ depotFile: `//D/Dev/${name}`, headRev: '3', headType: type, digest: yours },
		{ depotFile: `//D/Main/${name}`, headRev: '1', headType: type, digest: base },
		{ depotFile: `//D/Main/${name}`, headRev: '2', headType: type, digest: theirs },
	]
	const names = (recs: PreviewRecord[]) => recs.map(rec => rec.depotFile.split('/').pop()).join(',')

	// candidates: only a content resolve against the file's own history
	{
		const recs = [
			preview('a.uasset'),
			preview('typechange.uasset', { resolveType1: 'filetype' }),
			preview('moved.uasset', { resolveType1: 'move' }),
			preview('foreignbase.uasset', { baseName: '//D/Dev/foreignbase.uasset' }),
			preview('added.uasset', { action: 'branch', resolveType0: undefined, baseName: undefined, baseRev: undefined }),
			preview('deleted.uasset', { action: 'delete', resolveType0: undefined }),
		]
		assert(names(copyCandidates(recs)) === 'a.uasset', `only the plain content resolve is a candidate (got ${names(copyCandidates(recs))})`)
		assert(digestPaths([recs[0]]).join(' ') === '//D/Dev/a.uasset#3 //D/Main/a.uasset#1 //D/Main/a.uasset#2',
			`fstat target, base and source revisions (got ${digestPaths([recs[0]]).join(' ')})`)
	}

	// classification by digest
	{
		const recs = ['clean', 'same', 'conflict', 'keepyours', 'unchanged', 'text', 'nodigest'].map(name => preview(name))
		const fstat = [
			...digests('clean', 'B', 'B', 'T'),		// target unchanged: takes theirs
			...digests('same', 'X', 'B', 'X'),		// both made the same change: copy says up to date
			...digests('conflict', 'Y', 'B', 'T'),	// both changed: integrates and blocks as usual
			...digests('keepyours', 'Y', 'B', 'B'),	// source unchanged: resolve keeps yours
			...digests('unchanged', 'B', 'B', 'B'),
			...digests('text', 'B', 'B', 'T', 'text'),
			...digests('nodigest', '', 'B', 'T'),
		]
		assert(names(cleanBinaryMerges(recs, fstat)) === 'clean', `clean merges (got ${names(cleanBinaryMerges(recs, fstat))})`)

		// the target moved on since the preview: no digest for the revision previewed
		assert(cleanBinaryMerges([preview('clean', { workRev: '4' })], fstat).length === 0, 'a target revision without digests integrates as usual')

		assert(cleanBinaryMerges([preview('clean')], digests('clean', 'B', 'B', 'T', 'binary+l')).length === 1, 'binary+l is a binary')

		// only the target changed type: copy would take the source's
		const retyped = digests('clean', 'B', 'B', 'T')
		retyped[0].headType = 'binary+l'
		assert(cleanBinaryMerges([preview('clean')], retyped).length === 0, 'a target filetype the source lacks integrates as usual')
	}

	// what copy -v opened must match the plan
	{
		const planned = [preview('a'), preview('b')]
		const copy = (name: string, extra?: object) => ({ depotFile: `//D/Dev/${name}`, clientFile: `/ws/${name}`, action: 'integrate',
			fromFile: `//D/Main/${name}`, workRev: '3', endFromRev: '2', ...extra })
		assert(copiedAsPlanned(planned, [copy('a'), copy('b')]), 'opened as planned')
		assert(!copiedAsPlanned(planned, [copy('a')]), 'a file missing')
		assert(!copiedAsPlanned(planned, [copy('a'), copy('b', { workRev: '4' })]), 'target moved on')
		assert(!copiedAsPlanned(planned, [copy('a'), copy('b', { endFromRev: '3' })]), 'a later source revision')
		assert(!copiedAsPlanned(planned, [copy('a'), copy('b', { action: 'branch' })]), 'opened for another action')
		assert(!copiedAsPlanned(planned, [copy('a'), copy('b', { fromFile: '//D/Other/b' })]), 'copied from another file')
	}

	if (fails === 0) {
		logger.info(`Copy binaries tests passed (${assertions} assertions)`)
	}
	return fails
}
