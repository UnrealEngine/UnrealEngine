// Copyright Epic Games, Inc. All Rights Reserved.

import { ContextualLogger } from '../common/logger'
import { DescribeResult, PerforceContext } from '../common/perforce'
import { ShelfSubmitResult } from './branch-interfaces'
import { IPC } from './ipc'
import { checkShelfDescription, checkShelfSubmitBlockage, checkUnshelvedShelf } from './shelf-submit'
import { filterMembership, parseDescription } from './targets'

const colors = require('colors')
colors.enable()
colors.setTheme(require('colors/themes/generic-logging.js'))

const ROOT = '//Test/Target/...'

function shelf(overrides: Partial<DescribeResult>): DescribeResult {
	return {
		user: 'resolver',
		status: 'pending',
		description: 'Resolve\n',
		path: '//Test/Target/...',
		entries: [{ depotFile: '//Test/Target/a.txt', action: 'edit', rev: 3, type: 'text' }],
		date: null,
		...overrides
	}
}

// One node whose bot answers submit_shelf with whatever the test sets
function fakeRobo(answer: { result: ShelfSubmitResult | null, calls: number }) {
	const bot: any = {
		isRunning: true,
		submitShelf: async () => {
			++answer.calls
			return answer.result
		}
	}
	const branch = { parent: { botname: 'BOT' }, name: 'Source', displayName: 'Source', visibility: 'all', isMonitored: true, bot }
	const graph = { branches: [branch], getBranch: (name: string) => name.toUpperCase() === 'SOURCE' ? branch : undefined }
	return { getBranchGraph: (name: string) => name.toUpperCase() === 'BOT' ? graph : null, graphBots: new Map(), VERSION_STRING: 'test' } as any
}

export async function runTests(parentLogger: ContextualLogger) {
	const logger = parentLogger.createChild('ShelfSubmit')

	let fails = 0
	let assertions = 0
	let testName = ''
	const assert = (cond: boolean, msg: string) => {
		if (!cond) {
			logger.error(`"${testName}" failed: ${colors.error(msg)}`)
			++fails
		}
		++assertions
	}

	// ---- R1: opt in per edge, submitterFilter decides, fail closed ----
	const context = () => ({ p4: {} as PerforceContext, logger })
	testName = 'no submitterFilter: nobody may submit'
	assert(await filterMembership('anyone', undefined, context, logger, 'Shelf submitter') === 'nonmember', 'no filter is nonmember')

	testName = 'userlist submitterFilter'
	const userlist = { name: 'userlist', parameters: ['robomerge', 'Resolver.Bot'] }
	assert(await filterMembership('resolver.bot', userlist, context, logger, 'Shelf submitter') === 'member', 'listed user (any case) is a member')
	assert(await filterMembership('someone.else', userlist, context, logger, 'Shelf submitter') === 'nonmember', 'unlisted user is not')

	testName = 'a broken submitterFilter fails closed'
	assert(await filterMembership('robomerge', { name: '../escape', parameters: [] }, context, logger, 'Shelf submitter') === 'nonmember',
		'an unsafe filter name is nonmember')
	assert(await filterMembership('robomerge', { name: 'nosuchfilter', parameters: [] }, context, logger, 'Shelf submitter') === 'nonmember',
		'an unknown filter is nonmember')
	const throwing = () => { throw new Error('no context') }
	assert(await filterMembership('robomerge', userlist, throwing, logger, 'Shelf submitter') === 'nonmember',
		'a filter error is nonmember')

	// ---- R2: only a merge conflict blockage on this CL ----
	testName = 'blockage checks'
	const blockage = (overrides: object) => checkShelfSubmitBlockage({
		cl: 100, target: 'Target', blocked: true, blockageCl: 100, conflictKind: 'Merge conflict', ...overrides })
	assert(blockage({}) === null, 'a merge conflict on the CL is accepted')
	assert(/not blocked/.test(blockage({ blocked: false, blockageCl: undefined, conflictKind: undefined })!), 'an unblocked edge is refused')
	assert(/does not match blockage change CL "99"/.test(blockage({ blockageCl: 99 })!), 'a different blocked CL is refused')
	for (const kind of ['Approval required', 'Syntax error', 'Exclusive check-out', 'Commit failure'] as const) {
		assert(/only merge conflicts/.test(blockage({ conflictKind: kind }) || ''), `a '${kind}' blockage is refused`)
	}
	assert(/only merge conflicts/.test(blockage({ conflictKind: undefined })!), 'a blockage with no conflict record is refused')

	// ---- R3: the shelf itself ----
	testName = 'shelf description checks'
	assert(checkShelfDescription(shelf({}), 200, ROOT) === null, 'a valid shelf is accepted, whatever its description says')
	assert(/does not exist/.test(checkShelfDescription(null, 200, ROOT)!), 'a missing CL is refused')
	assert(/not a pending changelist/.test(checkShelfDescription(shelf({ status: 'submitted' }), 200, ROOT)!), 'a submitted CL is refused')
	assert(/no shelved files/.test(checkShelfDescription(shelf({ entries: [] }), 200, ROOT)!), 'an empty shelf is refused')
	const outside = checkShelfDescription(shelf({ entries: [
		{ depotFile: '//Test/Target/a.txt', action: 'edit', rev: 1, type: 'text' },
		{ depotFile: '//Test/TargetOther/b.txt', action: 'edit', rev: 1, type: 'text' }] }), 200, ROOT)
	assert(!!outside && /has 1 file\(s\) outside/.test(outside) && !outside.includes('TargetOther'),
		`files outside the target are counted, not named (the shelf could be anyone's): ${outside}`)
	assert(checkShelfDescription(shelf({ entries: [{ depotFile: '//test/target/A.txt', action: 'edit', rev: 1, type: 'text' }] }), 200, ROOT) === null,
		'the target check ignores case')

	testName = 'the unshelved shelf'
	const current = [
		{ depotFile: '//Test/Target/a.txt', action: 'edit', haveRev: 3, headRev: 3, headAction: 'edit' },
		{ depotFile: '//Test/Target/b.txt', action: 'integrate', haveRev: 7, headRev: 7, headAction: 'edit' },
		{ depotFile: '//Test/Target/new.txt', action: 'branch' },
		{ depotFile: '//Test/Target/gone.txt', action: 'delete', haveRev: 2, headRev: 2, headAction: 'edit' },
		{ depotFile: '//Test/Target/back.txt', action: 'branch', headRev: 4, headAction: 'delete' }
	]
	const check = (overrides: any) => checkUnshelvedShelf({ cl: 100, shelfCl: 200, notIntegrated: [], unresolved: [], files: current,
		shelvedCount: (overrides.files || current).length, ...overrides })
	const leftOut = check({ shelvedCount: current.length + 2 })
	assert(!!leftOut && /2 file\(s\) in shelf CL 200 could not be unshelved/.test(leftOut), `shelved files the workspace left out are refused: ${leftOut}`)
	assert(check({}) === null, 'a whole, resolved, current shelf is accepted, including a re-add over a deleted file')
	const notIntegrated = check({ notIntegrated: ['//Test/Target/other.txt'] })
	assert(!!notIntegrated && /does not integrate all of CL 100/.test(notIntegrated) && notIntegrated.includes('//Test/Target/other.txt'),
		`a file the shelf did not integrate is named: ${notIntegrated}`)
	const unresolved = check({ unresolved: ['//Test/Target/a.txt'] })
	assert(!!unresolved && /still to resolve: \/\/Test\/Target\/a\.txt/.test(unresolved), `a file left to resolve is named: ${unresolved}`)
	const stale = check({ files: [{ depotFile: '//Test/Target/b.txt', action: 'integrate', haveRev: 6, headRev: 7, headAction: 'edit' }] })
	assert(!!stale && /out of date/.test(stale) && stale.includes('#6') && stale.includes('#7'), `a shelf against an older revision is refused: ${stale}`)
	const addedMeanwhile = check({ files: [{ depotFile: '//Test/Target/new.txt', action: 'branch', headRev: 1, headAction: 'add' }] })
	assert(!!addedMeanwhile && /now exists at #1/.test(addedMeanwhile), `an add of a file added at head since is refused: ${addedMeanwhile}`)
	const both = check({ notIntegrated: ['x'], unresolved: ['y'] })
	assert(!!both && both.split('\n').length === 2, 'every problem is reported')
	const many = check({ notIntegrated: Array.from({ length: 25 }, (_, i) => `//Test/Target/f${i}.txt`) })
	assert(!!many && many.includes('f19.txt') && !many.includes('f20.txt') && many.endsWith('and 5 more'),
		`a long list is cut short, as it is stored and DM'd: ${many}`)

	// The submitted CL flows on: its new tags must parse, not raise "Unknown command"
	testName = 'the resolve tag is a known robomerge tag'
	const parsed = parseDescription('Fix\n#ROBOMERGE-CONFLICT resolved by ART (v2)\n', {
		isDefaultBot: true, graphBotName: 'BOT', cl: 300, aliasesUpper: [], macros: {}, logger })
	assert(parsed.errors.length === 0, `the resolve tag must not be a syntax error: ${parsed.errors.join('; ')}`)
	assert(!parsed.descFinal.some(line => /ROBOMERGE-CONFLICT/.test(line)), 'and it is not carried into further merges')

	// ---- R4: 403 only for an authorization failure ----
	testName = 'submit_shelf op status codes'
	const answer: { result: ShelfSubmitResult | null, calls: number } = { result: null, calls: 0 }
	const ipc = new IPC(fakeRobo(answer))
	const op = (query: { [key: string]: string }) => ipc.handle({ name: 'doNodeOp',
		args: ['BOT', 'Source', 'submit_shelf', { who: 'resolver.bot', tags: 'fte', cl: '100', target: 'Target', shelfCl: '200', ...query }] })

	answer.result = { success: false, message: 'resolver.bot is not authorized to submit shelves to Target', code: 'forbidden' }
	assert((await op({})).statusCode === 403, 'an authorization failure is a 403')
	answer.result = { success: false, message: 'Shelf CL 200 does not exist' }
	const refused = await op({})
	assert(refused.statusCode === 400 && refused.message === 'Shelf CL 200 does not exist', 'any other refusal is a 400 with the reason')
	answer.result = { success: true, message: 'Shelf 200 is queued to submit CL 100 to Target' }
	const queued = await op({})
	assert(queued.statusCode === 200 && queued.message === answer.result.message, 'a queued request is a 200 with the message')

	let passedResolvedBy: any = 'unset'
	const fake = fakeRobo(answer)
	fake.getBranchGraph('BOT').getBranch('Source').bot.submitShelf = async (...args: any[]) => {
		passedResolvedBy = args[6]
		return answer.result
	}
	const forwarding = new IPC(fake)
	await forwarding.handle({ name: 'doNodeOp', args: ['BOT', 'Source', 'submit_shelf',
		{ who: 'resolver.bot', tags: 'fte', cl: '100', target: 'Target', shelfCl: '200', resolvedBy: 'ART' }] })
	assert(passedResolvedBy === 'ART', `resolvedBy reaches the bot, saw ${passedResolvedBy}`)
	await forwarding.handle({ name: 'doNodeOp', args: ['BOT', 'Source', 'submit_shelf',
		{ who: 'resolver.bot', tags: 'fte', cl: '100', target: 'Target', shelfCl: '200', resolvedBy: '' }] })
	assert(passedResolvedBy === undefined, 'an empty resolvedBy is no resolvedBy')

	answer.calls = 0
	assert((await op({ shelfCl: 'x' })).statusCode === 400, 'a non-numeric shelfCl is a 400')
	assert((await op({ shelfCl: '12 34' })).statusCode === 400, 'a typo that starts with a number is not that number')
	assert((await op({ cl: '100abc' })).statusCode === 400, 'nor is a cl with trailing junk')
	assert((await op({ target: '' })).statusCode === 400, 'a missing target is a 400')
	assert(answer.calls === 0, 'bad parameters never reach the bot')

	logger.info(`Ran ${assertions} shelf submit assertions, ${fails} failed`)
	return fails
}
