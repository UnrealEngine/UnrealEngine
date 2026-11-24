// Copyright Epic Games, Inc. All Rights Reserved.

// Integrating a file that needs a content resolve sends the target revision to RoboMerge's workspace, and
// resolving it sends the source revision: twice the file's size for a binary. Where the digests show a binary
// merges cleanly (the target hasn't changed since the base), copy -v opens it as the merge with nothing sent.

// A file in the output of integrate -n -Ob -Or (p4 -ztag -Mj)
export interface PreviewRecord {
	depotFile: string
	fromFile: string
	action: string
	workRev?: string
	startFromRev?: string
	endFromRev?: string
	baseName?: string
	baseRev?: string
	resolveType0?: string
	resolveType1?: string
}

// A file revision in the output of fstat -Ol
export interface DigestRecord {
	depotFile: string
	headRev: string | number
	headType?: string
	digest?: string
}

// A file in the output of copy -v
export interface CopyRecord {
	depotFile: string
	clientFile: string
	action: string
	fromFile: string
	workRev?: string
	endFromRev?: string
}

// Files whose only resolve is of content against a base in the file they come from
export function copyCandidates(preview: PreviewRecord[]) {
	return preview.filter(rec => rec.action === 'integrate' && rec.resolveType0 === 'content' && !rec.resolveType1
		&& rec.baseName === rec.fromFile && !!rec.baseRev && !!rec.workRev && !!rec.endFromRev)
}

// The revisions to fstat -Ol for each candidate: target, base and source
export function digestPaths(candidates: PreviewRecord[]) {
	return candidates.flatMap(rec => [`${rec.depotFile}#${rec.workRev}`, `${rec.fromFile}#${rec.baseRev}`, `${rec.fromFile}#${rec.endFromRev}`])
}

// The binaries whose resolve would take the source's content: the target matches the base and the source doesn't
export function cleanBinaryMerges(candidates: PreviewRecord[], digests: DigestRecord[]) {
	const byRev = new Map<string, DigestRecord>()
	for (const rec of digests) {
		byRev.set(`${rec.depotFile}#${rec.headRev}`, rec)
	}

	return candidates.filter(rec => {
		const yours = byRev.get(`${rec.depotFile}#${rec.workRev}`)
		const base = byRev.get(`${rec.fromFile}#${rec.baseRev}`)
		const theirs = byRev.get(`${rec.fromFile}#${rec.endFromRev}`)
		return !!yours && !!base && !!theirs && !!yours.digest && !!base.digest && !!theirs.digest
			&& !!yours.headType && yours.headType.startsWith('binary')
			// copy takes the source's filetype, where a resolve may keep the target's
			&& yours.headType === theirs.headType
			&& yours.digest === base.digest
			// a target that already has the source's content can't be copied: p4 says it's up to date
			&& theirs.digest !== yours.digest
	})
}

// Whether copy -v opened each file as planned: from the same source revision, over the target revision the digests were for
export function copiedAsPlanned(planned: PreviewRecord[], copied: CopyRecord[]) {
	const byFile = new Map(copied.map(rec => [rec.depotFile, rec]))
	return copied.length === planned.length && planned.every(rec => {
		const copy = byFile.get(rec.depotFile)
		return !!copy && copy.action === 'integrate' && copy.fromFile === rec.fromFile && copy.workRev === rec.workRev && copy.endFromRev === rec.endFromRev
	})
}
