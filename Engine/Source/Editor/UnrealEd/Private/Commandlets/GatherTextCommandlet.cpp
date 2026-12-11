// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/GatherTextCommandlet.h"

#include "Commandlets/GatherTextFromAssetsCommandlet.h"
#include "Commandlets/GatherTextFromSourceCommandlet.h"
#include "GatherTextLocRecord.h"
#include "GeneralProjectSettings.h"
#include "HAL/FileManager.h"
#include "LocalizationFileUtil.h"
#include "LocalizationJob.h"
#include "LocalizationStepRegistry.h"
#include "LocInfoFile.h"
#include "Logging/StructuredLog.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GatherTextCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextCommandlet, Log, All);
namespace GatherTextCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;

	/** Runs a UGatherTextCommandletBase as a step of a localization job. Gathering walks assets, so it only exists
	 * where there is an editor; this is how the job reaches those steps and any project step still written as one. */
	class FCommandletStep final : public UE::Localization::Pipeline::IStep
	{
	public:
		FCommandletStep(UClass* InCommandletClass, const TArray<FString>& InSwitches, const TMap<FString, FString>& InParamVals)
			: Commandlet(NewObject<UGatherTextCommandletBase>(GetTransientPackage(), InCommandletClass))
			, Switches(InSwitches)
			, ParamVals(InParamVals)
		{
			check(Commandlet);
		}

		virtual bool ConfigurePhase(const UE::Localization::Pipeline::FStepContext& Context) override
		{
			EnsureInitialized(Context);
			return Commandlet->ConfigurePhase(Context.CommandletParams);
		}

		virtual EGatherTextCommandletPhase GetPhase() const override
		{
			return Commandlet->GetPhase();
		}

		virtual bool CanParallelize() const override
		{
			return Commandlet->CanParallelize();
		}

		virtual bool ShouldRunInDryRun() const override
		{
			// Decided from the parent command line alone, so the commandlet needs nothing from the job for it
			return Commandlet->ShouldRunInDryRun(Switches, ParamVals);
		}

		virtual bool Run(const UE::Localization::Pipeline::FStepContext& Context) override
		{
			EnsureInitialized(Context);
			return Commandlet->Main(Context.CommandletParams) == 0;
		}

		virtual FString GetDisplayName() const override
		{
			return Commandlet->GetClass()->GetName();
		}

		UGatherTextCommandletBase* GetCommandlet() const
		{
			return Commandlet.Get();
		}

		/** A commandlet is handed its manifest helper and revision control separately from construction, and the job
		 * only has those to give once it builds the step's context. */
		void EnsureInitialized(const UE::Localization::Pipeline::FStepContext& Context) const
		{
			if (bIsInitialized)
			{
				return;
			}
			bIsInitialized = true;

			Commandlet->SetEmbeddedContext(Context.HostContext);
			Commandlet->Initialize(Context.GatherManifestHelper, Context.SourceControlInfo);
		}

	private:
		TStrongObjectPtr<UGatherTextCommandletBase> Commandlet;

		/** The parent command line's switches and params, which is what a commandlet decides dry run behaviour from. */
		TArray<FString> Switches;
		TMap<FString, FString> ParamVals;

		mutable bool bIsInitialized = false;
	};
}

/**
 *	UGatherTextCommandlet
 */
UGatherTextCommandlet::UGatherTextCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

const FString UGatherTextCommandlet::UsageText
	(
	TEXT("GatherTextCommandlet usage...\r\n")
	TEXT("    <GameName> GatherTextCommandlet -Config=<path to config ini file> [-DryRun -DisableDryRunStartCleanup -EnableDryRunEndCleanup -EnableSCC -DisableSCCSubmit -GatherType=<All | Source | Asset | Metadata> -WorkspaceRevision=<revision> -IncrementalGather]\r\n")
	TEXT("    \r\n")
	TEXT("    <path to config ini file> Full path to the .ini config file that defines what gather steps the commandlet will run.\r\n")
	TEXT("    DryRun\t Runs every step without changing any real file: what a step writes goes to a _dryrun file beside the real one, which later steps read in its place, falling back to the real file when there is none. Steps that cannot run that way are skipped. Implies -DisableSCCSubmit, and revision control (-EnableSCC) is only read: nothing is checked out, submitted or reverted. -Preview is a deprecated name for it.\r\n")
	TEXT("    DisableDryRunStartCleanup\t Keeps the _dryrun files already there when a dry run starts, rather than deleting them, for a caller that runs several dry run steps in a row.\r\n")
	TEXT("    EnableDryRunEndCleanup\t Deletes the _dryrun files when a dry run ends. By default they are left for inspection.\r\n")
	TEXT("    EnableSCC\t Enables revision control and allows the commandlet to check out files for editing.\r\n")
	TEXT("    DisableSCCSubmit\t Prevents the commandlet from submitting checked out files in revision control that have been edited.\r\n")
	TEXT("    GatherType\t Only performs a gather on the specified type of file (currently only works in a dry run). Source only runs commandlets that gather source files. Asset only runs commandlets that gather asset files. All runs commandlets that gather both source and asset files. Leaving this param out implies a gather type of All.")
	TEXT("Metadata only runs commandlets that gather metadata files. All runs commandlets that gather both source and asset files. Leaving this param out implies a gather type of All.\r\n")
	TEXT("    WorkspaceRevision\t The revision control revision that the whole workspace is synced to (eg, a Perforce changelist number). Only pass it when it's known for sure. The steps that record a gather revision next to their manifest record this one; leaving this param out makes them clear the one they recorded, as their manifest no longer matches it.\r\n")
	TEXT("    IncrementalGather\t Gathers again only the files that changed since each target's gather revision, and keeps the rest of its manifest. A target is gathered in full when that isn't possible (eg, its gather revision or the workspace revision is unknown). Needs -WorkspaceRevision and revision control (-EnableSCC), which a dry run only reads.\r\n")
	);


int32 UGatherTextCommandlet::Main( const FString& Params )
{
	return Execute(Params, nullptr);
}

int32 UGatherTextCommandlet::Execute(const FString& Params, const TSharedPtr<const FGatherTextCommandletEmbeddedContext>& InEmbeddedContext)
{
	EmbeddedContext = InEmbeddedContext;

	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);
	if (Switches.Contains(TEXT("help")) || Switches.Contains(TEXT("Help")))
	{
		UE_LOGF(LogGatherTextCommandlet, Display, "%ls", *UsageText);
		return 0;
	}

	// Build up the complete list of config files to process
	TArray<FString> GatherTextConfigPaths;
	if (const FString* ConfigParamPtr = ParamVals.Find(UGatherTextCommandletBase::ConfigParam))
	{
		ConfigParamPtr->ParseIntoArray(GatherTextConfigPaths, TEXT(";"));
	}

	if (const FString* ConfigListFileParamPtr = ParamVals.Find(TEXT("ConfigList")))
	{
		if (FPaths::FileExists(*ConfigListFileParamPtr))
		{
			TArray<FString> ConfigFiles;
			FFileHelper::LoadFileToStringArray(ConfigFiles, **ConfigListFileParamPtr);
			if (ConfigFiles.Num() > 0)
			{
				GatherTextConfigPaths.Append(MoveTemp(ConfigFiles));
			}
			else
			{
				UE_LOGFMT(LogGatherTextCommandlet, Warning, "There are no config file paths in specified config ,list '{configList}'. Please check to see the is correctly populated.",
					("configList", *ConfigListFileParamPtr),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}
		}
		else
		{
			UE_LOGFMT(LogGatherTextCommandlet, Warning, "Specified config list file '{configList}' does not exist. No additional config files from -ConfigList can be added.",
				("configList", *ConfigListFileParamPtr),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
	}

	// @TODOLocalization: Handle the case where -config and -ConfigList both specify the same files.
	// Currently that would just mean that the config files will be launched with the relevant commandlets multiple times. The results should be correct, but it's wasted work.
	
	// Turn all relative paths into absolute paths 
	const FString& ProjectBasePath = UGatherTextCommandletBase::GetProjectBasePath();
	for (FString& GatherTextConfigPath : GatherTextConfigPaths)
	{
		if (FPaths::IsRelative(GatherTextConfigPath))
		{
			GatherTextConfigPath = FPaths::Combine(*ProjectBasePath, *GatherTextConfigPath);
		}
		GatherTextConfigPath = FConfigCacheIni::NormalizeConfigIniPath(GatherTextConfigPath);
	}

	if (GatherTextConfigPaths.Num() == 0)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Error, "-config or -ConfigList not specified. If -ConfigList was specified, please check that the file path is valid.\n{usageText}",
			("usageText", UsageText),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	bRunningDryRun = UGatherTextCommandletBase::IsDryRun(Switches);
	if (bRunningDryRun)
	{
		// The steps are handed -DryRun only, so the deprecated name is reported once, here
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (Switches.Remove(UGatherTextCommandletBase::PreviewSwitch) > 0)
		{
			UE_LOGF(LogGatherTextCommandlet, Warning, "-Preview is deprecated; use -DryRun instead.");
			Switches.AddUnique(UGatherTextCommandletBase::DryRunSwitch);
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		UE_LOGF(LogGatherTextCommandlet, Display, "Running a dry run: steps write _dryrun files beside the real ones and read them in their place. Steps that cannot run that way are skipped.");
		// -GatherType is only valid in a dry run right now 
		if (const FString* GatherTypeParamPtr = ParamVals.Find(UGatherTextCommandletBase::GatherTypeParam))
		{
			UE_LOGF(LogGatherTextCommandlet, Display, "Running commandlet with gather type %ls. Only %ls files will be gathered.", **GatherTypeParamPtr, **GatherTypeParamPtr);
		}
		else
		{
			// if the -GatherType param is not specified, we default to gathering both source, asset and metadata
			UE_LOGF(LogGatherTextCommandlet, Display, "-GatherType param not specified. Commandlet will gather source, assset and metadata.");
		}
	}

	// A dry run changes no real file, so its revision control only reads: what would check out, submit or revert a file does nothing (see
	// FLocalizationReadOnlySCC), while what reads it still works (eg, an incremental gather listing the files that changed)
	const bool bEnableSourceControl = Switches.Contains(UGatherTextCommandletBase::EnableSourceControlSwitch);
	const bool bDisableSubmit = Switches.Contains(UGatherTextCommandletBase::DisableSubmitSwitch) || bRunningDryRun;

	// Every step of this process writes through the redirection, and reads what earlier steps of it wrote
	const UE::Localization::FileUtil::FScopedDryRun DryRun(bRunningDryRun);

	TSharedPtr<FLocalizationSCC> CommandletSourceControlInfo;
	if (bEnableSourceControl)
	{
		if (bRunningDryRun)
		{
			CommandletSourceControlInfo = MakeShared<FLocalizationReadOnlySCC>();
		}
		else
		{
			CommandletSourceControlInfo = MakeShared<FLocalizationSCC>();
		}

		FText SCCErrorStr;
		if (!CommandletSourceControlInfo->IsReady(SCCErrorStr))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision Control error: {error}",
				("error", SCCErrorStr.ToString()),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}

	// The workspace revision being gathered is recorded next to the manifests as their gather revision (see UGenerateGatherManifestCommandlet)
	// It's only taken from the command line, given by whoever synced the workspace when they know it for sure, as it can't be reliably
	// queried from revision control: a workspace can have files synced at different revisions (eg, UAT Localize syncs the localization data
	// to head), so the newest synced revision can be newer than the gathered files
	{
		WorkspaceRevision = ParamVals.FindRef(UGatherTextCommandletBase::WorkspaceRevisionParam);
		if (!WorkspaceRevision.IsEmpty())
		{
			UE_LOGFMT(LogGatherTextCommandlet, Display, "Gathering at workspace revision {revision}.",
				("revision", *WorkspaceRevision),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
		else
		{
			ParamVals.Remove(UGatherTextCommandletBase::WorkspaceRevisionParam);
			UE_LOGFMT(LogGatherTextCommandlet, Display, "The workspace revision is unknown (no -WorkspaceRevision); the steps that record a gather revision will clear it.",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
	}

	// An incremental gather lists the files that changed since each target's gather revision, so it needs revision control (-EnableSCC; a dry
	// run only reads it)
	// Note: It only sees the changes submitted between the gather revision and the workspace revision, so the workspace must be synced to the
	// workspace revision, without local changes (eg, on a build machine): a local change has no revision to record as the gather revision
	bIncrementalGather = Switches.Contains(UGatherTextCommandletBase::IncrementalGatherSwitch);
	if (bIncrementalGather)
	{
		if (!CommandletSourceControlInfo)
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "An incremental gather (-{incrementalGatherSwitch}) needs revision control (-{enableSourceControlSwitch}).",
				("incrementalGatherSwitch", UGatherTextCommandletBase::IncrementalGatherSwitch),
				("enableSourceControlSwitch", UGatherTextCommandletBase::EnableSourceControlSwitch),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}

		UE_LOGFMT(LogGatherTextCommandlet, Display, "Running an incremental gather.",
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	}

	double AllCommandletExecutionStartTime = FPlatformTime::Seconds();

	// Every param (bar the config list, which is per-step) and every switch is passed through to the steps, which decide for
	// themselves whether any of it applies to them
	FString GeneratedParamsAndSwitches;
	for (const TTuple<FString, FString>& ParamVal : ParamVals)
	{
		if (ParamVal.Key != UGatherTextCommandletBase::ConfigParam)
		{
			GeneratedParamsAndSwitches += FString::Printf(TEXT(" -%s=%s"), *ParamVal.Key, *ParamVal.Value);
		}
	}
	for (const FString& Switch : Switches)
	{
		GeneratedParamsAndSwitches += FString::Printf(TEXT(" -%s"), *Switch);
	}

	// Teach the job how to reach the steps that only exist in an editor - the gathers, and anything a project has added as a
	// commandlet of its own. They are kept by step, to be initialized as the job creates them and prepared for an incremental
	// gather once a config is scheduled.
	TMap<const UE::Localization::Pipeline::IStep*, GatherTextCommandlet::FCommandletStep*> CommandletStepsBySteps;
	TFunction<TUniquePtr<UE::Localization::Pipeline::IStep>(FName)> PreviousHostResolver = UE::Localization::Pipeline::FStepRegistry::SetHostResolver(
		[&Switches, &ParamVals, &CommandletStepsBySteps](FName CommandletClassName) -> TUniquePtr<UE::Localization::Pipeline::IStep>
	{
		UClass* CommandletClass = FindFirstObject<UClass>(*CommandletClassName.ToString(), EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("UGatherTextCommandlet::ProcessGatherConfig"));
		if (!CommandletClass)
		{
			return nullptr;
		}

		TUniquePtr<GatherTextCommandlet::FCommandletStep> Step = MakeUnique<GatherTextCommandlet::FCommandletStep>(CommandletClass, Switches, ParamVals);
		CommandletStepsBySteps.Add(Step.Get(), Step.Get());
		return Step;
	});
	ON_SCOPE_EXIT
	{
		UE::Localization::Pipeline::FStepRegistry::SetHostResolver(MoveTemp(PreviousHostResolver));
	};

	UE::Localization::Pipeline::FJobRequest JobRequest;
	JobRequest.ConfigFilePaths = GatherTextConfigPaths;
	JobRequest.AdditionalStepArguments = MoveTemp(GeneratedParamsAndSwitches);
	JobRequest.WorkspaceRevision = WorkspaceRevision;

	// A monolithic config declares every step in one file, so a caller asking for only some cannot select within it
	// the way it can with modular configs, and an Import would run its gather steps too. Only the names are taken
	// here; the job does the filtering.
	if (const FString* LocalizationStepsParamPtr = ParamVals.Find(TEXT("LocalizationSteps")))
	{
		TArray<FString> StepNames;
		LocalizationStepsParamPtr->ParseIntoArray(StepNames, TEXT(","));

		for (FString& StepName : StepNames)
		{
			StepName.TrimStartAndEndInline();
			if (!StepName.IsEmpty())
			{
				JobRequest.RequestedStepNames.Add(MoveTemp(StepName));
			}
		}
	}

	JobRequest.DefaultCopyrightNotice = GetDefault<UGeneralProjectSettings>()->CopyrightNotice;
	JobRequest.bIsRunningDryRun = bRunningDryRun;
	// The job schedules the steps, so the cleanup is its own when this commandlet runs on its own. Run by a scheduler of
	// its own (eg, the Localize automation command), this commandlet is one of that scheduler's steps: the scheduler
	// passes -DisableDryRunStartCleanup and not -EnableDryRunEndCleanup, so the job cleans up nothing, and the scheduler
	// does it for every step it runs.
	// Cleared at the start so this run reads nothing a previous one left behind, and kept at the end unless asked, so what
	// each step produced can be inspected.
	JobRequest.bDeleteDryRunFilesAtStart = !Switches.Contains(UGatherTextCommandletBase::DisableDryRunStartCleanupSwitch);
	JobRequest.bDeleteDryRunFilesAtEnd = Switches.Contains(UGatherTextCommandletBase::EnableDryRunEndCleanupSwitch);
	JobRequest.bScheduleOnly = Switches.Contains(TEXT("ScheduleOnly"));
	JobRequest.SourceControlInfo = CommandletSourceControlInfo;
	JobRequest.HostContext = EmbeddedContext;
	JobRequest.OnPhaseExecuted = [](EGatherTextCommandletPhase Phase)
	{
		if (Phase == EGatherTextCommandletPhase::PostUpdateManifests)
		{
			// No longer need the asset gather workers after the manifests have been updated
			FGatherTextFromAssetsWorkerDirector::Get().StopWorkers();
		}
	};
	JobRequest.OnAllPhasesExecuted = []()
	{
		FGatherTextFromAssetsWorkerDirector::Get().StopWorkers();

		UGatherTextFromSourceCommandlet::LogStats();
	};

	// Every commandlet is set up as soon as it exists, before the job asks it anything, as it always was. The Sites of the
	// manifest's text, which the steps record while adding their text and GenerateGatherManifest saves next to the manifest,
	// are one set per target, shared by its steps: the job builds one manifest helper per config, which identifies its target.
	struct FTargetTextSites
	{
		/** Held so that no other config's helper can take this one's address while the job runs */
		TSharedPtr<FLocTextHelper> GatherManifestHelper;
		TSharedPtr<UE::GatherText::FTextSites> TextSites;
	};
	TMap<const FLocTextHelper*, FTargetTextSites> TextSitesByTargets;
	JobRequest.OnStepScheduling = [&CommandletStepsBySteps, &TextSitesByTargets](
		UE::Localization::Pipeline::IStep& Step, const UE::Localization::Pipeline::FStepContext& Context)
	{
		if (GatherTextCommandlet::FCommandletStep* const* CommandletStep = CommandletStepsBySteps.Find(&Step))
		{
			(*CommandletStep)->EnsureInitialized(Context);

			FTargetTextSites& TargetTextSites = TextSitesByTargets.FindOrAdd(&Context.GatherManifestHelper.Get());
			if (!TargetTextSites.TextSites)
			{
				TargetTextSites.GatherManifestHelper = Context.GatherManifestHelper;
				TargetTextSites.TextSites = MakeShared<UE::GatherText::FTextSites>();
			}
			(*CommandletStep)->GetCommandlet()->SetTextSites(TargetTextSites.TextSites);
		}
	};

	if (bIncrementalGather)
	{
		JobRequest.OnConfigScheduled = [this, &CommandletStepsBySteps, &CommandletSourceControlInfo](const UE::Localization::Pipeline::FScheduledConfig& ScheduledConfig)
		{
			// An incremental gather needs every step that updates the manifest to be able to do it from only the changed files
			FString IncompatibleStepName;
			TArray<UGatherTextCommandletBase*> IncrementalGatherCommandlets;
			int32 NumAssetGatherSteps = 0;
			for (const UE::Localization::Pipeline::FScheduledStepInfo& StepInfo : ScheduledConfig.Steps)
			{
				if (!IncompatibleStepName.IsEmpty() || StepInfo.Phase > EGatherTextCommandletPhase::PostUpdateManifests)
				{
					continue;
				}

				GatherTextCommandlet::FCommandletStep* const* CommandletStep = CommandletStepsBySteps.Find(StepInfo.Step);
				UGatherTextCommandletBase* const Commandlet = CommandletStep ? (*CommandletStep)->GetCommandlet() : nullptr;
				if (Commandlet && Commandlet->CanGatherIncrementally())
				{
					IncrementalGatherCommandlets.Add(Commandlet);
					if (Commandlet->IsA<UGatherTextFromAssetsCommandlet>())
					{
						++NumAssetGatherSteps;
					}
				}
				else
				{
					IncompatibleStepName = FString::Printf(TEXT("%s (%s)"), *StepInfo.SectionName, *StepInfo.DisplayName);
				}
			}

			// Each step still filters its files as in a full gather, and only keeps those that changed
			// Note: An incremental gather always has revision control (see above)
			check(CommandletSourceControlInfo);
			if (const TSharedPtr<FGatherTextIncrementalGatherContext> TargetIncrementalGatherContext = DecideIncrementalGather(*CommandletSourceControlInfo, ScheduledConfig.ConfigFilePath, ScheduledConfig.TargetName, ScheduledConfig.PlatformSplitMode, IncompatibleStepName, NumAssetGatherSteps))
			{
				for (UGatherTextCommandletBase* IncrementalGatherCommandlet : IncrementalGatherCommandlets)
				{
					IncrementalGatherCommandlet->SetIncrementalGatherContext(TargetIncrementalGatherContext);
				}
			}
			return true;
		};
	}

	bool bJobSucceeded = false;
	{
		UE::Localization::Pipeline::FLocalizationJob Job(MoveTemp(JobRequest));
		bJobSucceeded = Job.Run();
	}

	if (!bJobSucceeded)
	{
		if (CommandletSourceControlInfo.IsValid() && !bDisableSubmit)
		{
			FText SCCErrorStr;
			if (!CommandletSourceControlInfo->CleanUp(SCCErrorStr))
			{
				UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision Control error: {error}",
					("error", SCCErrorStr.ToString()),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}
		}
		return -1;
	}

	if (Switches.Contains(TEXT("ScheduleOnly")))
	{
		// Only wanted to see how the tasks would be scheduled, but not actually run the work
		return 0;
	}

	if (CommandletSourceControlInfo.IsValid() && !bDisableSubmit)
	{
		FText SCCErrorStr;
		if (CommandletSourceControlInfo->CheckinFiles(GetChangelistDescription(GatherTextConfigPaths), SCCErrorStr))
		{
			UE_LOGF(LogGatherTextCommandlet, Log, "Submitted Localization files.");
		}
		else
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision control error: {error}",
				("error", SCCErrorStr.ToString()),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			if (!CommandletSourceControlInfo->CleanUp(SCCErrorStr))
			{
				UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision control error post-cleanup: {error}",
					("error", SCCErrorStr.ToString()),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}
			return -1;
		}
	}
	UE_LOGF(LogGatherTextCommandlet, Display, "Completed all steps in %.2f seconds", FPlatformTime::Seconds() - AllCommandletExecutionStartTime);

	// Note: Other things use the below log as a tracker for GatherText completing successfully - DO NOT remove or edit this line without also updating those places
	UE_LOGF(LogGatherTextCommandlet, Display, "GatherText completed with exit code 0");
	return 0;
}

TSharedPtr<FGatherTextIncrementalGatherContext> UGatherTextCommandlet::DecideIncrementalGather(const FLocalizationSCC& InSourceControlInfo, const FString& GatherTextConfigPath, const FString& LocalizationTargetName, const ELocTextPlatformSplitMode PlatformSplitMode, const FString& IncompatibleStepName, const int32 NumAssetGatherSteps)
{
	auto GatherInFull = [&LocalizationTargetName](const FString& InReason)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Display, "Incremental gather: target '{target}' will be gathered in full, as {reason}.",
			("target", *LocalizationTargetName),
			("reason", *InReason),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	};

	auto GatherInFullWithWarning = [&LocalizationTargetName](const FString& InReason)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Warning, "Incremental gather: target '{target}' will be gathered in full, as {reason}.",
			("target", *LocalizationTargetName),
			("reason", *InReason),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	};

	if (WorkspaceRevision.IsEmpty())
	{
		GatherInFull(TEXT("the workspace revision is unknown (no -WorkspaceRevision)"));
		return nullptr;
	}

	if (PlatformSplitMode != ELocTextPlatformSplitMode::None)
	{
		GatherInFull(TEXT("its platform data is split (PlatformSplitMode)"));
		return nullptr;
	}

	if (!IncompatibleStepName.IsEmpty())
	{
		GatherInFull(FString::Printf(TEXT("its step %s can't be gathered incrementally"), *IncompatibleStepName));
		return nullptr;
	}

	// The asset steps of a target report to the same context, by the outermost packages that their text is named under (eg, the world of an
	// external actor): when a step gathers a world again, the merge drops the world's previous text, including that of external packages that
	// another asset step has but didn't gather again, so a target with several asset steps is gathered in full
	if (NumAssetGatherSteps > 1)
	{
		GatherInFull(FString::Printf(TEXT("it has %d asset gather steps (GatherTextFromAssets)"), NumAssetGatherSteps));
		return nullptr;
	}

	FString DestinationPath;
	FString ManifestName;
	if (!GetPathFromConfig(TEXT("CommonSettings"), TEXT("DestinationPath"), DestinationPath, GatherTextConfigPath) || !GetStringFromConfig(TEXT("CommonSettings"), TEXT("ManifestName"), ManifestName, GatherTextConfigPath))
	{
		GatherInFull(TEXT("its config has no destination path or manifest name in the 'CommonSettings' section"));
		return nullptr;
	}

	// The previous manifest is kept for the files that didn't change, so it must exist
	const FString ManifestPath = FPaths::ConvertRelativePathToFull(DestinationPath) / ManifestName;
	if (!FPaths::FileExists(ManifestPath))
	{
		GatherInFull(FString::Printf(TEXT("there's no previous manifest '%s'"), *ManifestPath));
		return nullptr;
	}

	FString GatherRevision;
	if (FString Reason;
		!UE::Localization::LocInfo::ReadGatherRevision(UE::Localization::LocInfo::GetLocInfoPath(DestinationPath, ManifestName), GatherRevision, Reason))
	{
		GatherInFull(Reason);
		return nullptr;
	}

	// A workspace older than the gather revision would gather back older text (eg, a target gathered on a newer sync)
	const bool bNothingToGatherAgain = GatherRevision.Equals(WorkspaceRevision, ESearchCase::CaseSensitive);
	if (!bNothingToGatherAgain)
	{
		bool bIsGatherRevisionNewer = false;
		if (FText Error;
			!InSourceControlInfo.IsRevisionNewer(GatherRevision, WorkspaceRevision, bIsGatherRevisionNewer, Error))
		{
			GatherInFullWithWarning(FString::Printf(TEXT("its gather revision '%s' couldn't be compared with the workspace revision '%s' (%s)"), *GatherRevision, *WorkspaceRevision, *Error.ToString()));
			return nullptr;
		}
		if (bIsGatherRevisionNewer)
		{
			GatherInFullWithWarning(FString::Printf(TEXT("its gather revision '%s' is newer than the workspace revision '%s'"), *GatherRevision, *WorkspaceRevision));
			return nullptr;
		}
	}

	// The previous Sites (in the localization record file) tell which previous text to keep, as the manifest only names one Site per text:
	// without them, the target is gathered in full, which writes them for the next gather (eg, a target last gathered before Sites were recorded)
	const TSharedRef<UE::GatherText::FTextSites> PreviousTextSites = MakeShared<UE::GatherText::FTextSites>();
	if (FString Reason; !PreviousTextSites->Load(UE::GatherText::GetLocRecordPath(DestinationPath, ManifestName), Reason))
	{
		GatherInFull(Reason);
		return nullptr;
	}

	// The previous manifest completes the text gathered again, after the gather: check that it loads now, while the target can still be gathered
	// in full (it's checked last, as it's the costliest check: GenerateGatherManifest loads it again for the merge)
	if (FText Error; !FLocTextHelper(LocalizationTargetName, /*InLocFileNotifies*/nullptr).LoadManifest(ManifestPath, ELocTextHelperLoadFlags::Load, &Error))
	{
		GatherInFullWithWarning(FString::Printf(TEXT("its previous manifest '%s' couldn't be loaded (%s)"), *ManifestPath, *Error.ToString()));
		return nullptr;
	}

	TSharedRef<FGatherTextIncrementalGatherContext> TargetIncrementalGatherContext = MakeShared<FGatherTextIncrementalGatherContext>();
	TargetIncrementalGatherContext->GatherRevision = GatherRevision;
	TargetIncrementalGatherContext->WorkspaceRevision = WorkspaceRevision;
	TargetIncrementalGatherContext->PreviousManifestPath = ManifestPath;
	TargetIncrementalGatherContext->PreviousTextSites = PreviousTextSites;

	if (bNothingToGatherAgain)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Display, "Incremental gather: target '{target}' has nothing to gather again, as it was gathered at the workspace revision '{revision}'.",
			("target", *LocalizationTargetName),
			("revision", *WorkspaceRevision),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	}
	else
	{
		UE_LOGFMT(LogGatherTextCommandlet, Display, "Incremental gather: target '{target}' is gathered from the files changed since its gather revision '{gatherRevision}'.",
			("target", *LocalizationTargetName),
			("gatherRevision", *GatherRevision),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	}
	return TargetIncrementalGatherContext;
}

FText UGatherTextCommandlet::GetChangelistDescription(const TArray<FString>& GatherTextConfigPaths) const
{
	FString ProjectName = FApp::GetProjectName();
	if (ProjectName.IsEmpty())
	{
		ProjectName = TEXT("Engine");
	}

	FString ChangeDescriptionString = FString::Printf(TEXT("[Localization Update] %s\n\n"), *ProjectName);

	ChangeDescriptionString += TEXT("Targets:\n");
	for (const FString& GatherTextConfigPath : GatherTextConfigPaths)
	{
		const FString TargetName = FPaths::GetBaseFilename(GatherTextConfigPath, true);
		ChangeDescriptionString += FString::Printf(TEXT("  %s\n"), *TargetName);
	}

	return FText::FromString(MoveTemp(ChangeDescriptionString));
}
