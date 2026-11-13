// Copyright Epic Games, Inc. All Rights Reserved.

import { ContextualLogger } from '../common/logger'
import { NodeBot } from './nodebot'
import { RoboArgs } from './roboargs'

const colors = require('colors')
colors.enable()
colors.setTheme(require('colors/themes/generic-logging.js'))

export async function runTests(parentLogger: ContextualLogger) {
	const logger = parentLogger.createChild('StompVerify')
	let fails = 0
	let assertions = 0
	const expect = (name: string, cond: boolean, got: unknown) => {
		if (!cond) {
			logger.error(`${name} failed: ${colors.error(JSON.stringify(got))}`)
			++fails
		}
		++assertions
	}

	const savedArgs = RoboArgs.args
	RoboArgs.Init({vault: '/nonexistent-vault-for-tests', stompVerifyBatchSize: 1000} as any)

	// B was branched in the stream from A. Like p4, the stub adds an inherited record of
	// A's history after B's own record when asked for -i.
	const ownA = {depotFile: '//Src/A.uasset', rev0: '2', change0: '20'}
	const ownB = {depotFile: '//Src/B.uasset', rev0: '1', change0: '15'}
	const inheritedA = {depotFile: '//Src/A.uasset', rev0: '1', change0: '10'}
	const calls: boolean[] = []
	const bot: any = Object.create(NodeBot.prototype)
	bot.nodeBotLogger = logger
	bot.p4 = {
		filelogMany: async (_ws: any, _args: string[], _long: boolean, inherited = true) => {
			calls.push(inherited)
			return inherited ? [ownA, ownB, inheritedA] : [ownA, ownB]
		}
	}
	const byDepot: Map<string, any> = await bot._batchedFilelogByDepot(['//Src/A.uasset#2,2', '//Src/B.uasset#1,1'], false, 'source')
	expect('stomp verify asks for filelog without -i', calls.length === 1 && calls[0] === false, calls)
	expect("each file keeps its own record, not another queried file's inherited one",
		byDepot.get('//Src/A.uasset') === ownA && byDepot.get('//Src/B.uasset') === ownB, [...byDepot.entries()])

	if (savedArgs) {
		RoboArgs.Init(savedArgs)
	}

	if (fails === 0) {
		logger.info(`Stomp verify tests passed (${assertions} assertions)`)
	}
	else {
		logger.error(`Stomp verify tests: ${fails} failure(s) across ${assertions} assertions`)
	}
	return fails
}
