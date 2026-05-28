// Copyright Epic Games, Inc. All Rights Reserved.
import { P4Client, P4Util } from '../framework'
import { SimpleMainAndReleaseTestBase, streams } from '../SimpleMainAndReleaseTestBase'

const TEXT_FILENAME = 'test.txt'

// Verifies the tokenizer catches typos in the #ROBOMERGE prefix itself.
export class SyntaxErrorPrefixTypo extends SimpleMainAndReleaseTestBase {
	async setup() {
		await this.p4.depot('stream', this.depotSpec())
		await this.createStreamsAndWorkspaces(streams)

		this.mainClient = this.getClient('Main')

		await P4Util.addFileAndSubmit(this.mainClient, TEXT_FILENAME, 'Initial content')

		await this.initialPopulate()
	}

	async run() {
		await P4Util.editFile(this.mainClient, TEXT_FILENAME, 'change')
		await P4Util.submit(this.mainClient, `Edit with typo'd robomerge tag\n#ROBOMREGE somebranch`)
	}

	verify() {
		return this.ensureBlocked('Main')
	}

	allowSyntaxErrors() {
		return true
	}

	private mainClient!: P4Client
}
