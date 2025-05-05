// Copyright Epic Games, Inc. All Rights Reserved.

import * as fs from 'fs';
import { Args } from '../common/args';
import { ContextualLogger } from '../common/logger';
import { VersionReader } from '../common/version';
import { PerforceContext, Workspace } from '../common/perforce';
import semver = require('semver')

/**
 * Descriptions of major versions in settings layout
 * Original / Unversioned / 0.0.0 - The original Robomerge settings, completely unversioned. Pre-Nov 2018
 * 1.0.0 - Slack message storage overhaul Nov 2018
 * 2.2.2 - No change to settings structure -- Going to match Robomerge versions from now on -- May 2019
 * 3.0.0 - Branchbot.ts is split into NodeBot and EdgeBot classes, adding edges settings.
 *       - Reworked pause object into seperate 'manual pause' and 'blockage' objects, need to migrate old data - Sept. '19
 * 3.0.2 - Fix for pause state serialisation.
 * 3.1.0 - Remove backwards compatibility before 3.0.2
 */
const VERSION = VersionReader.getPackageVersion()

let args: Args
export function settingsInit(inArgs: Args) {
	args = inArgs
}
	

const jsonlint: any = require('jsonlint-mod')

function readFileToString(filename: string) {
	try {
		return fs.readFileSync(filename, 'utf8');
	}
	catch (e) {
		return null;
	}
}

export class Context {
	readonly path: string[];
	protected object: { [key: string]: any };

	constructor(settings: Settings, topLevelObjectName: string);
	constructor(settings: Settings, pathToElement: string[]);
	constructor(private settings: Settings, pathToElement: string | string[]) {
		if (typeof(pathToElement) === "string") {
			this.path = [ pathToElement ]
		} else {
			this.path = pathToElement
		}
		
		const settingsObject: any = settings.object;

		// Start on highest level and proceed down the tree
		this.object = settingsObject
		for (let index = 0; index < this.path.length; index++) {
			const elementName = this.path[index]
			if (this.object[elementName] === undefined) {
				this.object[elementName] = {};
			} else if (typeof(this.object[elementName]) !== "object") {
				throw new Error(`Error finding object element for ${this.path.slice(0, index).join('->')}`);
			}
			
			this.object = this.object[elementName]
		}
	}

	getInt(name: string, dflt?: number) {
		let val = parseInt(this.get(name));
		return isNaN(val) ? (dflt === undefined ? 0 : dflt) : val;
	}
	get(name: string) {
		return this.object[name];
	}
	getSubContext(name: string | string[]): Context {
		const path = typeof(name) === "string" ? [...this.path, name] : [...this.path, ...name]
		return new Context(this.settings, path)
	}
	set(name: string, value: any) {
		this.object[name] = value;
		this.settings._saveObject();
	}
}

type FilePurpose = 
	'PERSISTENCE' |
	'BACKUP' |
	'TEMP'

const FilePurposeExtensionMap = {
	'PERSISTENCE' : '.json',
	'BACKUP' : '.bak',
	'TEMP' : '.save'
}

function getPersistenceFilepath(botname: string) {
	return args.persistenceDir + `/${botname.toLowerCase()}.settings`
}

export class Settings {
	filename: string
	enableSave: boolean
	object: { [key: string]: any }
	private	lastPersistBackupTime: Date
	private readonly settingsLogger: ContextualLogger
	private readonly p4workspace?: Workspace

	constructor(botname: string, parentLogger: ContextualLogger, private p4: PerforceContext) {
		this.settingsLogger = parentLogger.createChild('Settings')

		this.lastPersistBackupTime = new Date(Date.now())
		this.filename = getPersistenceFilepath(botname)
		if (args.persistenceBackupFrequency > 0) {
			this.p4workspace = {directory: fs.realpathSync(args.persistenceDir), name: args.persistenceBackupWorkspace}
		}

		// see if we should enable saves
		this.enableSave = !process.env["NOSAVE"];
		if (this.enableSave)
			this.settingsLogger.verbose(`Reading settings from ${this.getFilename('PERSISTENCE')}`);
		else
			this.settingsLogger.info("Saving config has been disabled by NOSAVE environment variable");

		// load the object from disk
		let filebits = readFileToString(this.getFilename('PERSISTENCE'));
		let objVersion : semver.SemVer
		if (filebits)
			this.object = jsonlint.parse(filebits);
		else {
			// Create "empty" settings object, but include latest version so we don't needless enter migration code
			this.object = {
				version: VERSION.raw
			};
			objVersion = VERSION
		}

		// Originally we did not version configuration.
		// If we have no version, assume it needs all migrations
		if (!this.object.version) {
			this.settingsLogger.warn("No version found in settings data.")
			objVersion = new semver.SemVer('0.0.0')
		} 
		// Ensure we have a semantic version 
		else {
			const fileSemVer = semver.coerce(String(this.object.version))
			if (fileSemVer) {
				objVersion = fileSemVer
			} else {
				throw new Error(`Found version field in settings file, but it does not appear to be a semantic version: "${this.object.version}"`)
			}
		}

		if (semver.lt(objVersion, '3.0.2')) {
			throw new Error(`Settings files prior to 3.0.2 are unsupported`)
		}

		/**
		 * MIGRATION CODE SECTION START
		 */
		// For comparison later
		const previousObjVersion = new semver.SemVer(objVersion)

		// We're up to date!
		if (previousObjVersion.compare(VERSION) !== 0) {
			this.settingsLogger.info(`Changing settings version from '${previousObjVersion.raw}' to '${VERSION.raw}'`)
		}

		/**
		 * MIGRATION CODE SECTION FINISH
		 */
		
		this.object.version = VERSION.raw
		this._saveObject(true);
	}

	getContext(name: string) {
		return new Context(this, name);
	}

	private getFilename(purpose: FilePurpose) {
		return this.filename + FilePurposeExtensionMap[purpose]
	}

	_saveObject(ensureInP4?: boolean) {
		if (this.enableSave) {

			const persistentFile = this.getFilename('PERSISTENCE')
			const tempFile = this.getFilename('TEMP')

			if (fs.existsSync(persistentFile)) {
				fs.copyFileSync(persistentFile,this.getFilename('BACKUP'))
			}

			let filebits = JSON.stringify(this.object, null, '  ')
			fs.writeFileSync(tempFile, filebits, "utf8")

			fs.copyFileSync(tempFile, persistentFile)

			if (this.p4workspace) {
				if (ensureInP4) {
					this.p4.fstat(this.p4workspace, persistentFile)
					.then((fstat) => {
						if (fstat.length == 0 || fstat[0].headAction == 'delete') {
							this.p4.new_cl(this.p4workspace!, "Adding persistent backup", [])
							.then((cl: number) => {
								this.p4.add(this.p4workspace!, cl, persistentFile, "text+wS64")
								.then(() => this.p4.submit(this.p4workspace!, cl))
							})
						}
					})
				}
				else if ((Date.now() - this.lastPersistBackupTime.getTime()) / 60000 >= args.persistenceBackupFrequency) {
					this.lastPersistBackupTime = new Date(Date.now())

					this.p4.sync(this.p4workspace, persistentFile, {opts: ['-k']})
					.then(() => this.p4.new_cl(this.p4workspace!, "Updating persistent backup"))
					.then((cl: number) => {
						this.p4.edit(this.p4workspace!, cl, persistentFile, ['-k'])
						.then(() => this.p4.submit(this.p4workspace!, cl))
					})
					
				}
			}
		}
	}
}

