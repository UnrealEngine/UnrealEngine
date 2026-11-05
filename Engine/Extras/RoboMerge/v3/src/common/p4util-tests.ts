// Copyright Epic Games, Inc. All Rights Reserved.

import { ContextualLogger } from './logger'
import { decodeP4Path } from './p4util'

const colors = require('colors')
colors.enable()
colors.setTheme(require('colors/themes/generic-logging.js'))

export async function runTests(parentLogger: ContextualLogger) {
	const logger = parentLogger.createChild('P4Util')

	let fails = 0
	let assertions = 0
	const check = (input: string, expected: string) => {
		const actual = decodeP4Path(input)
		if (actual !== expected) {
			logger.error(`decodeP4Path("${input}") failed: ${colors.error(`expected "${expected}", got "${actual}"`)}`)
			++fails
		}
		++assertions
	}

	check('//Depot/Main/plain/file.txt', '//Depot/Main/plain/file.txt')
	check('//Depot/Main/external/%40vscode/l10n/browser.js', '//Depot/Main/external/@vscode/l10n/browser.js')
	check('//Depot/Main/a%23b%2Ac%25d.txt', '//Depot/Main/a#b*c%d.txt')
	// a literal % followed by 40 is stored as %2540 and must decode to %40, not @
	check('//Depot/Main/%2540.txt', '//Depot/Main/%40.txt')
	check('//Depot/Main/%40%40.txt', '//Depot/Main/@@.txt')

	if (fails === 0) {
		logger.info(`P4Util tests passed (${assertions} assertions)`)
	}
	else {
		logger.error(`P4Util tests: ${fails} failure(s) across ${assertions} assertions`)
	}
	return fails
}
