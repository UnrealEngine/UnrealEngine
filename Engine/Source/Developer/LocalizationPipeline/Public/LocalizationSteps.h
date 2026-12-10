// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationConfigReader.h"
#include "LocalizationJobHostContext.h"
#include "LocalizationStepPhase.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#define UE_API LOCALIZATIONPIPELINE_API

class FLocalizationSCC;
class FLocTextHelper;

namespace UE::Localization::Pipeline
{

/** Everything a step needs from the job running it. Steps are given the job's manifest helper rather than
 * building their own, so file-write notifications, platform split mode and copyright notice stay the job's. */
struct FStepContext
{
	FStepContext(FConfigReader InConfig, TSharedRef<FLocTextHelper> InGatherManifestHelper)
		: Config(MoveTemp(InConfig))
		, GatherManifestHelper(MoveTemp(InGatherManifestHelper))
	{
	}

	/** The config file and section this step reads its settings from. */
	FConfigReader Config;

	/** The job's manifest helper. Steps load their own target data, but take their notifies from this. */
	TSharedRef<FLocTextHelper> GatherManifestHelper;

	/** Revision control to check files out through, or null when the job runs without it. */
	TSharedPtr<FLocalizationSCC> SourceControlInfo;

	/** The full command line the job generated for this step. The engine's steps read Config and the fields here, and
	 * ignore this; it is here for host-supplied commandlets, which still take their arguments as a string. */
	FString CommandletParams;

	/** Hooks from whatever is hosting the job, or null when it is running standalone. */
	TSharedPtr<const FJobHostContext> HostContext;

	/** True in a dry run, where what a step writes through UE::Localization::FileUtil::WriteFileIfModified goes to _dryrun
	 * files that later steps read in place of the real ones, and nothing else may be changed. */
	bool bIsRunningDryRun = false;

	/** Revision control revision the whole workspace is synced to, recorded in the localization info file as the step's
	 * revision. Empty when it isn't known for sure, which makes the step clear what it recorded instead. */
	FString WorkspaceRevision;

	/** When the run started (-TimeStamp), so that every target's word count report row in a run carries the same time.
	 * Unset to use the current time. */
	TOptional<FDateTime> Timestamp;

	/** False when this run skipped the gather steps of the config being run, eg, an import-only run of a config that also
	 * gathers. Conflicts are recorded into GatherManifestHelper as the gather steps run, so without them the conflict
	 * report would be empty, and it is left as it is rather than written that way. */
	bool bHasGatheredText = true;
};

/** One schedulable unit of a job, named in a config file by its CommandletClass key. Steps that only read and
 * write files are implemented in this module, each in its own LocalizationStep*.h; gathering walks assets, so the host
 * supplies those - see FStepRegistry. */
class IStep
{
public:
	virtual ~IStep() = default;

	/** Called once before GetPhase so a step can work out which phase it belongs in. */
	virtual bool ConfigurePhase(const FStepContext& Context)
	{
		return true;
	}

	/** Which phase this step has to run in. */
	virtual EStepPhase GetPhase() const
	{
		return EStepPhase::Undefined;
	}

	/** Whether this step may run alongside others in its phase. If true, Run may be called from any thread. */
	virtual bool CanParallelize() const
	{
		return false;
	}

	/** Whether this step can run in a dry run: it writes only through WriteFileIfModified, and changes nothing else.
	 * Asked before the step is configured, so it cannot depend on the config. */
	virtual bool ShouldRunInDryRun() const
	{
		return false;
	}

	/** How the logs name this step, or empty to name it by the CommandletClass its config gave. */
	virtual FString GetDisplayName() const
	{
		return FString();
	}

	virtual bool Run(const FStepContext& Context) = 0;
};

}

#undef UE_API
