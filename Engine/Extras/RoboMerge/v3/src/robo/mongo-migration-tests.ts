// Copyright Epic Games, Inc. All Rights Reserved.

// Integration test for the node-rename persistence migration against a REAL Mongo.
// Unlike node-rename-tests.ts (which unit-tests the pure applyNodeRenames), this
// drives the actual Settings.CreateAsync + migrateRenamedNodes path so the
// verified-write / delete / read-back / slackmessages-updateMany code is exercised
// against a live database.
//
// Requires a Mongo reachable at ROBO_TEST_MONGO_URI (default localhost). The
// companion run-mongo-migration-test.sh spins one up in Docker. Not part of the
// pure unit-tests.js run (that one needs no services).

import { ContextualLogger } from '../common/logger'
import { RoboArgs } from './roboargs'
import { Settings } from './settings'

const mongoose = require('mongoose')
const BotModel = require('./models/bot')
const SlackMessagesModel = require('./models/slackmessages')

const colors = require('colors')
colors.enable()
colors.setTheme(require('colors/themes/generic-logging.js'))

const BOTNAME = 'renamemigrationtest'   // Settings lowercases botname; records use this
const MONGO_URI = process.env['ROBO_TEST_MONGO_URI'] || 'mongodb://127.0.0.1:27017/robomerge_migration_test'

function makeArgs(): any {
	return {
		vault: '/nonexistent-vault-for-tests',
		mongoDB_URI: MONGO_URI,
		alwaysPersistToFile: false,
		persistenceBackupFrequency: 0,
		persistenceDir: '.',
		maxStompFileCount: 20000,
	}
}

async function clearTestData() {
	await BotModel.collection.deleteMany({ botname: BOTNAME })
	await SlackMessagesModel.collection.deleteMany({ botname: BOTNAME })
}

async function seed() {
	await BotModel.collection.insertMany([
		{ botname: BOTNAME, nodename: 'OLDNODE', details: {
			lastCl: 42, edges: {},
			conflicts: [{ blockedBranchName: 'OLDNODE', targetBranchName: 'DOWNSTREAM', cl: 1 }],
			version: '0.0.0' } },
		{ botname: BOTNAME, nodename: 'SIBLING', details: {
			lastCl: 7, edges: { OLDNODE: { lastCl: 99 }, OTHER: { lastCl: 5 } },
			conflicts: [{ blockedBranchName: 'SIBLING', targetBranchName: 'OLDNODE', cl: 2 }],
			version: '0.0.0' } },
		{ botname: BOTNAME, nodename: 'DOWNSTREAM', details: {
			lastCl: 3, edges: {}, version: '0.0.0' } },
	])
	await SlackMessagesModel.collection.insertMany([
		{ botname: BOTNAME, cl: 100, branchName: 'OLDNODE', channel: 'C1', timestamp: '100.1', message: {} },
		{ botname: BOTNAME, cl: 101, branchName: 'SIBLING', channel: 'C1', timestamp: '101.1', message: {} },
	])
}

async function run() {
	const logger = new ContextualLogger('MongoMigration')
	RoboArgs.Init(makeArgs())

	let fails = 0
	let assertions = 0
	let testName = 'setup'
	const assert = (cond: boolean, msg: string) => {
		if (!cond) {
			logger.error(`"${testName}" failed: ${colors.error(msg)}`)
			++fails
		}
		++assertions
	}

	try {
		await mongoose.connect(MONGO_URI, { serverSelectionTimeoutMS: 8000 })
	}
	catch (err) {
		logger.error(`Could not connect to Mongo at ${MONGO_URI}: ${err}`)
		process.exitCode = 1
		return
	}

	try {
		await clearTestData()
		await seed()

		// Drive the real startup + migration path.
		testName = 'migration run'
		await Settings.CreateAsync(BOTNAME, logger, {} as any,
			[{ newName: 'NEWNODE', previousNames: ['OLDNODE'] }])

		const bot = async (nodename: string) => BotModel.collection.findOne({ botname: BOTNAME, nodename })

		// ---- node record moved OLD -> NEW with state intact ----
		testName = 'node record moved'
		const newRec = await bot('NEWNODE')
		const oldRec = await bot('OLDNODE')
		assert(!!newRec, 'NEWNODE record should exist')
		assert(newRec && newRec.details.lastCl === 42, 'NEWNODE should carry OLD lastCl (42)')
		assert(oldRec === null, 'OLDNODE record should be deleted after verified move')

		// ---- own conflict names rewritten, unrelated target left alone ----
		testName = 'conflict names on moved record'
		assert(newRec.details.conflicts[0].blockedBranchName === 'NEWNODE', 'blockedBranchName -> NEWNODE')
		assert(newRec.details.conflicts[0].targetBranchName === 'DOWNSTREAM', 'unrelated target untouched')

		// ---- sibling edge + conflict remapped ----
		testName = 'sibling remap'
		const sib = await bot('SIBLING')
		assert(sib.details.edges.NEWNODE && sib.details.edges.NEWNODE.lastCl === 99, 'sibling edge rekeyed to NEWNODE')
		assert(sib.details.edges.OLDNODE === undefined, 'stale sibling edge key removed')
		assert(sib.details.edges.OTHER && sib.details.edges.OTHER.lastCl === 5, 'unrelated sibling edge intact')
		assert(sib.details.conflicts[0].targetBranchName === 'NEWNODE', 'sibling conflict target -> NEWNODE')

		// ---- slackmessages branchName remapped ----
		testName = 'slackmessages remap'
		const oldSlack = await SlackMessagesModel.collection.findOne({ botname: BOTNAME, branchName: 'OLDNODE' })
		const movedSlack = await SlackMessagesModel.collection.findOne({ botname: BOTNAME, cl: 100 })
		const sibSlack = await SlackMessagesModel.collection.findOne({ botname: BOTNAME, cl: 101 })
		assert(oldSlack === null, 'no slack message should remain under OLDNODE')
		assert(movedSlack && movedSlack.branchName === 'NEWNODE', 'slack message branchName -> NEWNODE')
		assert(sibSlack && sibSlack.branchName === 'SIBLING', 'unrelated slack message untouched')

		// ---- safe re-run: running again is a no-op and does not clobber ----
		testName = 'safe re-run'
		await Settings.CreateAsync(BOTNAME, logger, {} as any,
			[{ newName: 'NEWNODE', previousNames: ['OLDNODE'] }])
		const newRec2 = await bot('NEWNODE')
		assert(newRec2 && newRec2.details.lastCl === 42, 're-run keeps NEWNODE state')
		assert((await bot('OLDNODE')) === null, 're-run leaves no OLDNODE record')
	}
	catch (err) {
		logger.error(`Unexpected error: ${(err as Error).stack || err}`)
		++fails
	}
	finally {
		await clearTestData()
		await mongoose.disconnect()
	}

	if (fails === 0) {
		logger.info(`Mongo migration tests passed (${assertions} assertions)`)
	}
	else {
		logger.error(`Mongo migration tests: ${fails} failure(s) across ${assertions} assertions`)
	}
	process.exitCode = fails
}

run()
