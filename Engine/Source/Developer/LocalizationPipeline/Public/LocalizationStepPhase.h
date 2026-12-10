// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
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

/** Which localization step a phase belongs to, or nullptr for Initialize and Finalize. Those two are lifecycle
 * phases, not content work, so a caller filtering by requested step must never drop them. */
UE_API const TCHAR* GetLocalizationStepForPhase(EStepPhase Phase);

/** Whether a step name selects config-driven steps - Gather, Import, Export or Compile. Download and Upload are
 * vendor exchanges with no config of their own. */
UE_API bool IsConfigDrivenStep(const FString& StepName);

/** Which localization step a config's CommandletClass belongs to, or nullptr if unknown. A gather step cannot be
 * created without an editor, so a monolithic config declaring one has to be recognised by name instead. The report
 * step belongs to GenerateReports, which a requested Gather includes. */
UE_API const TCHAR* GetLocalizationStepForCommandletClass(const FString& CommandletClassName);

}

#undef UE_API
