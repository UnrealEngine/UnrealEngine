// Copyright Epic Games, Inc. All Rights Reserved.

import { Args } from '../common/args';

export class RoboArgs {

	private static _args: Args
	
	static Init(args: Args) {
		this._args = args
	}

	static getExclusiveLockOpenedsToRun() {
		return this._args.exclusiveLockOpenedsToRun
	}

	static get args() {
		return this._args
	}
}