// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** Phases a job runs its steps over, so a step cannot be scheduled alongside one it depends on. Run in the order
 * declared here; within a phase, sequential steps run before parallel ones. */
enum class EStepPhase : uint8
{
	/** Runs before the Initialize phase starts */
	PreInitialize = 0,
	/** The main Initialize phase (eg, to perform initialization needed by the other phases) */
	Initialize,
	/** Runs after the Initialize phase ends */
	PostInitialize,

	/** Runs before the UpdateManifests phase starts */
	PreUpdateManifests,
	/** The main UpdateManifests phase, where text is harvested and the manifest files are updated on-disk */
	UpdateManifests,
	/** Runs after the UpdateManifests phase ends */
	PostUpdateManifests,

	/** Runs before the UpdateArchives phase starts */
	PreUpdateArchives,
	/** The main UpdateArchives phase, where the archive files are updated on-disk from the current manifest state */
	UpdateArchives,
	/** Runs after the UpdateArchives phase ends */
	PostUpdateArchives,

	/** Runs before the Import phase starts */
	PreImport,
	/** The main Import phase, where the archive files are updated on-disk from external file data (eg, PO files) */
	Import,
	/** Runs after the Import phase ends */
	PostImport,

	/** Runs before the Export phase starts */
	PreExport,
	/** The main Export phase, where external file data (eg, PO files), are updated from the archives */
	Export,
	/** Runs after the Export phase ends */
	PostExport,

	/** Runs before the Compile phase starts */
	PreCompile,
	/** The main Compile phase, where runtime files (eg, LocRes files), are updated from the archives */
	Compile,
	/** Runs after the Compile phase ends */
	PostCompile,

	/** Runs before the Finalize phase starts */
	PreFinalize,
	/** The main Finalize phase (eg, to perform clean-up or reporting of work done by the other phases) */
	Finalize,
	/** Runs after the Finalize phase ends */
	PostFinalize,

	/** Internal; do not use */
	NumPhases,

	/**
	 * No specific phase has been specified, and this will be scheduled in whichever phase we are currently building.
	 * You should upgrade your step to use a specific phase to ensure it gets sequenced correctly!
	 */
	Undefined,

	/** Internal; do not use */
	FirstPhase = PreInitialize,
};

UE_API const TCHAR* LexToString(EStepPhase Phase);

}

#undef UE_API
