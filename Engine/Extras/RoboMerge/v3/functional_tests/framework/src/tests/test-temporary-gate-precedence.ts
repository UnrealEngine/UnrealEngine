// Copyright Epic Games, Inc. All Rights Reserved.
import bent = require('bent')
import { EDGE_OPERATION_URL_TEMPLATE, EdgeProperties, FunctionalTest, getRootDataClient, P4Client, P4Util,
	RobomergeBranchSpec, Stream } from '../framework'
import * as system from '../system'

const streams: Stream[] = [
	{name: 'Main', streamType: 'mainline'},
	{name: 'Dev-Gated', streamType: 'development', parent: 'Main'}
]

const GATE_FILENAME = 'TestTemporaryGatePrecedence-gate.json'

// A temporary gate and a branchmap-configured (e.g. CIS) gate coexist: the effective gate is
// the lower of the two CLs. A temporary gate can only hold integration further back, never
// push past the configured gate. This exercises that interaction in both directions.
export class TestTemporaryGatePrecedence extends FunctionalTest {
	gateClient!: P4Client
	clA = -1 // rev 2
	clB = -1 // rev 3
	clC = -1 // rev 4 -- the configured (fixed) gate
	clD = -1 // rev 5

	async setup() {
		await this.p4.depot('stream', this.depotSpec())
		await this.createStreamsAndWorkspaces(streams)

		this.gateClient = await getRootDataClient(this.p4, 'RoboMergeDataGates_' + this.constructor.name,
			'//RoboMergeDataGates/Main', 'Main')

		const mainClient = this.getClient('Main', 'testuser1')
		await P4Util.addFileAndSubmit(mainClient, 'test.txt', 'Initial content')
		await this.p4.populate(this.getStreamPath('Dev-Gated'), 'Initial branch of files from Main')

		this.clA = await P4Util.editFileAndSubmit(mainClient, 'test.txt', 'Initial content\n\nA')
		this.clB = await P4Util.editFileAndSubmit(mainClient, 'test.txt', 'Initial content\n\nA\n\nB')
		this.clC = await P4Util.editFileAndSubmit(mainClient, 'test.txt', 'Initial content\n\nA\n\nB\n\nC')
		this.clD = await P4Util.editFileAndSubmit(mainClient, 'test.txt', 'Initial content\n\nA\n\nB\n\nC\n\nD')

		// configured gate fixed at clC (rev 4) for the life of the test
		await P4Util.addFile(this.gateClient, GATE_FILENAME, JSON.stringify({Change: this.clC}))
		await this.gateClient.submit('Added gate')
	}

	private async edgeOp(target: string, op: string, query: string = '') {
		const url = EDGE_OPERATION_URL_TEMPLATE
			.replace('<bot>', this.botName)
			.replace('<node>', this.fullBranchName('Main'))
			.replace('<edge>', this.fullBranchName(target))
			.replace('<op>', op) + query
		try {
			await bent('POST', 'string', 200)(url)
		}
		catch (err: any) {
			throw new Error(`${op} error: ` + (await err.responseBody))
		}
	}

	// Opening or moving a gate forward triggers a catch-up the bot's idle signal can't predict
	// (it reports idle while still paused at the old gate), so poll for the revision.
	private async waitForHeadRevision(stream: string, filename: string, expectedRev: number) {
		for (let attempt = 0; ; attempt++) {
			await this.waitForRobomergeIdle()
			try {
				await this.checkHeadRevision(stream, filename, expectedRev)
				return
			}
			catch (err) {
				if (attempt >= 9) {
					throw err
				}
				await system.sleep(3)
			}
		}
	}

	async run() {
		// Configured gate is clC (rev 4). Edge starts force-paused.

		// Temp gate BELOW the configured gate -> temp clamps the effective gate down to clA (rev 2).
		await this.edgeOp('Dev-Gated', 'set_temp_gate', `?cl=${this.clA}&reason=test`)
		await this.edgeOp('Dev-Gated', 'unpause')
		await this.waitForHeadRevision('Dev-Gated', 'test.txt', 2)
		await system.sleep(8)
		await this.checkHeadRevision('Dev-Gated', 'test.txt', 2)

		// Move the temp gate forward to clB (rev 3), still below the configured gate.
		await this.edgeOp('Dev-Gated', 'set_temp_gate', `?cl=${this.clB}&reason=test`)
		await this.waitForHeadRevision('Dev-Gated', 'test.txt', 3)

		// Remove the temp gate -> the configured gate (clC, rev 4) governs.
		await this.edgeOp('Dev-Gated', 'remove_temp_gate', '?reason=test')
		await this.waitForHeadRevision('Dev-Gated', 'test.txt', 4)

		// Temp gate ABOVE the configured gate -> it does not clamp; the configured gate (rev 4)
		// still wins, so the fifth revision stays held back.
		await this.edgeOp('Dev-Gated', 'set_temp_gate', `?cl=${this.clD}&reason=test`)
		await system.sleep(8)
		await this.checkHeadRevision('Dev-Gated', 'test.txt', 4)
	}

	verify() {
		return Promise.all([
			this.checkHeadRevision('Main', 'test.txt', 5),
			this.checkHeadRevision('Dev-Gated', 'test.txt', 4)
		])
	}

	getBranches(): RobomergeBranchSpec[] {
		const mainSpec = this.makeForceAllBranchDef('Main', ['Dev-Gated'])
		mainSpec.initialCL = 1
		return [
			mainSpec,
			this.makeForceAllBranchDef('Dev-Gated', [])
		]
	}

	getEdges(): EdgeProperties[] {
		return [{
			from: this.fullBranchName('Main'),
			to: this.fullBranchName('Dev-Gated'),
			forcePause: true,
			initialCL: 1,
			lastGoodCLPath: this.gateClient.stream + '/' + GATE_FILENAME
		}]
	}
}
