// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/GenerateGatherManifestCommandlet.h"

#include "Commandlets/Commandlet.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GatherTextManifestMerge.h"
#include "GatherTextLocRecord.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "LocInfoFile.h"
#include "LocTextHelper.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "Templates/SharedPointer.h"
#include "Trace/Detail/Channel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateGatherManifestCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGenerateManifestCommandlet, Log, All);
namespace GenerateGatherManifestCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace GenerateManifestHelper
{
	FString GetManifestFileExtension()
	{
		static const FString ManifestFileExtension= TEXT(".manifest");
		return ManifestFileExtension;
	}

	/** Returns true if the passed in file has a .manifest extension. Else returns false. */
	bool IsManifestFileExtensionValid(const FString& InManifestFilename)
	{
		return InManifestFilename.EndsWith(GenerateManifestHelper::GetManifestFileExtension());
	}
} // namespace GenerateManifestHelper

/**
 *	UGenerateGatherManifestCommandlet
 */
UGenerateGatherManifestCommandlet::UGenerateGatherManifestCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

int32 UGenerateGatherManifestCommandlet::Main( const FString& Params )
{
	UE_SCOPED_TIMER(TEXT("UGenerateGatherManifestCommandlet::Main"), LogGenerateManifestCommandlet, Display);
	// Parse command line - we're interested in the param vals
	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine( *Params, Tokens, Switches, ParamVals );
	// A dry run saves the manifest as a _dryrun file, which later steps and other targets that depend on it read in place of
	// the real one (see UE::Localization::FileUtil::FScopedDryRun)
	const bool bRunningDryRun = UGatherTextCommandletBase::IsDryRun(Switches);

	// Set config file.
	const FString* ParamVal = ParamVals.Find( FString( TEXT("Config") ) );
	FString GatherTextConfigPath;

	if ( ParamVal )
	{
		GatherTextConfigPath = *ParamVal;
	}
	else
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "No config specified.",
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// Set config section.
	ParamVal = ParamVals.Find( FString( TEXT("Section") ) );
	FString SectionName;

	if ( ParamVal )
	{
		SectionName = *ParamVal;
	}
	else
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "No config section specified.",
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// Get destination path.
	FString DestinationPath;
	if( !GetPathFromConfig( *SectionName, TEXT("DestinationPath"), DestinationPath, GatherTextConfigPath ) )
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "No destination path specified.",
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// Get manifest name.
	FString ManifestName;
	if( !GetStringFromConfig( *SectionName, TEXT("ManifestName"), ManifestName, GatherTextConfigPath ) )
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "No manifest name specified.",
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	if (!GenerateManifestHelper::IsManifestFileExtensionValid(ManifestName))
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Found manifest file {file} is malformed. All manifest files should have a {extension} extension.",
			("file", *ManifestName),
			("extension", *GenerateManifestHelper::GetManifestFileExtension()),
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	//Grab any manifest dependencies
	TArray<FString> ManifestDependenciesList;
	GetPathArrayFromConfig(*SectionName, TEXT("ManifestDependencies"), ManifestDependenciesList, GatherTextConfigPath);

	// Check that all the dependent manifest files have valid file extensions
	for (const FString& ManifestDependency : ManifestDependenciesList)
	{
		if (!GenerateManifestHelper::IsManifestFileExtensionValid(ManifestDependency))
		{
			UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Found manifest dependency {file} is malformed. All manifest files should have a {extension} extension.",
				("file", *ManifestDependency),
				("extension", *GenerateManifestHelper::GetManifestFileExtension()),
				("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}
	for (const FString& ManifestDependency : ManifestDependenciesList)
	{
		FText OutError;
		if (!GatherManifestHelper->AddDependency(ManifestDependency, &OutError))
		{
			UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Failed to add manifest dependency {dependencyManifest}. Error: {error}",
				("dependencyManifest", *ManifestDependency),
				("error", *OutError.ToString()),
				("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}

	// For an incremental gather, the text gathered again is completed with the previous manifest's text of what the gather steps still filter in
	// and didn't gather again
	if (IsGatheringIncrementally())
	{
		FLocTextHelper PreviousManifestHelper(GatherManifestHelper->GetTargetName(), /*InLocFileNotifies*/nullptr);
		if (FText LoadError; !PreviousManifestHelper.LoadManifest(IncrementalGatherContext->PreviousManifestPath, ELocTextHelperLoadFlags::Load, &LoadError))
		{
			UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Incremental gather: failed to load the previous manifest {file}: {error}",
				("file", *IncrementalGatherContext->PreviousManifestPath),
				("error", *LoadError.ToString()),
				("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}

		UE::GatherText::FPreviousManifestOwners PreviousManifestOwners;
		PreviousManifestOwners.FilteredPackages = IncrementalGatherContext->FilteredPackages;
		PreviousManifestOwners.GatheredPackages = IncrementalGatherContext->GatheredPackages;
		PreviousManifestOwners.FilteredFiles = IncrementalGatherContext->FilteredFiles;
		PreviousManifestOwners.GatheredFiles = IncrementalGatherContext->GatheredFiles;

		// A text that several packages or files gather with the same namespace and key has one context, which names one of them, so the previous
		// Sites, which record all of them, tell whether to keep it: it's kept while one of them is unchanged

		// The file Sites are relative to the base path that the gather steps wrote them with
		FString GatheredSourceBasePath;
		GetPathFromConfig(*SectionName, TEXT("GatheredSourceBasePath"), GatheredSourceBasePath, GatherTextConfigPath);
		if (GatheredSourceBasePath.IsEmpty())
		{
			GatheredSourceBasePath = UGatherTextCommandletBase::GetProjectBasePath();
		}

		// GatherText always gives the steps Sites, and loads the previous ones for an incremental gather (see UGatherTextCommandlet::DecideIncrementalGather)
		check(TextSites && IncrementalGatherContext->PreviousTextSites);

		UE::GatherText::FMergePreviousManifestStats MergeStats;
		UE::GatherText::MergePreviousManifest(PreviousManifestHelper, *IncrementalGatherContext->PreviousTextSites, GatheredSourceBasePath, PreviousManifestOwners, *GatherManifestHelper, *TextSites, MergeStats);

		UE_LOGFMT(LogGenerateManifestCommandlet, Display, "Incremental gather: kept {keptSiteCount} Sites of the previous manifest, and dropped {droppedSiteCount}; kept {keptCount} of its contexts ({withoutSiteCount} with no Site), and dropped {droppedCount}.",
			("keptSiteCount", MergeStats.NumKeptSites),
			("droppedSiteCount", MergeStats.NumDroppedSites),
			("keptCount", MergeStats.NumKeptContexts),
			("withoutSiteCount", MergeStats.NumContextsWithoutSite),
			("droppedCount", MergeStats.NumDroppedContexts),
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
	}

	// Trim the manifest to remove any entries that came from a dependency
	GatherManifestHelper->TrimManifest();
	
	const FString ManifestPath = FPaths::ConvertRelativePathToFull(DestinationPath) / ManifestName;
	FText ManifestSaveError;
	if (!GatherManifestHelper->SaveManifest(ManifestPath, &ManifestSaveError))
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Save error: {error}",
			("error", *ManifestSaveError.ToString()),
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// Save every Site of the manifest's text next to it, for the next incremental gather (see UE::GatherText::FTextSites), keeping only the text
	// that the trimmed manifest has (eg, not that of a dependency)
	// Note: Like the manifest, a preview run saves them under its preview name
	if (TextSites)
	{
		TextSites->KeepManifestTexts(*GatherManifestHelper);

		const FString LocRecordPath = UE::GatherText::GetLocRecordPath(DestinationPath, ManifestName);
		if (!TextSites->Save(LocRecordPath, GatherManifestHelper->GetLocFileNotifies()))
		{
			UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Failed to save the localization record file {file}.",
				("file", *LocRecordPath),
				("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}

	// Record the revision control revision that the manifest was gathered at (the workspace revision passed on by UGatherTextCommandlet),
	// so that a later gather knows what has changed since
	// This goes in a small file next to the manifest rather than in the manifest itself, so that recording a new revision doesn't rewrite
	// a potentially large manifest
	// A full gather replaces the manifest whatever was gathered before, so it replaces the recorded revision whatever it was too: with the
	// workspace revision when it's given, otherwise by clearing it, as the manifest no longer matches it
	// Note: Dry runs leave it untouched, as their manifests are temporary (an incremental dry run reads the recorded revision, never writes it)
	const FString WorkspaceRevision = ParamVals.FindRef(WorkspaceRevisionParam);
	const FString LocInfoPath = UE::Localization::LocInfo::GetLocInfoPath(DestinationPath, ManifestName);
	if (!bRunningDryRun && !WorkspaceRevision.IsEmpty())
	{
		if (!UE::Localization::LocInfo::RecordStepRevision(LocInfoPath, UE::Localization::LocInfo::StepNames::Gather, WorkspaceRevision,
			UE::Localization::LocInfo::EStepRevisions::LastSucceeded | UE::Localization::LocInfo::EStepRevisions::LastChanged, GatherManifestHelper->GetLocFileNotifies()))
		{
			return -1;
		}
	}
	else if (!bRunningDryRun && FPaths::FileExists(LocInfoPath))
	{
		if (!UE::Localization::LocInfo::ClearStepRevisions(LocInfoPath, UE::Localization::LocInfo::StepNames::Gather, GatherManifestHelper->GetLocFileNotifies()))
		{
			UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Failed to save the localization info file {file}.",
				("file", *LocInfoPath),
				("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}

	// A gather changes which keys the archives must hold translations for, so whatever the import recorded no longer covers
	// them and the next import must run, even when nothing new comes from the localization provider
	if (!bRunningDryRun && !UE::Localization::LocInfo::ClearStepRevisions(LocInfoPath, UE::Localization::LocInfo::StepNames::Import, GatherManifestHelper->GetLocFileNotifies()))
	{
		UE_LOGFMT(LogGenerateManifestCommandlet, Error, "Failed to save the localization info file {file}.",
			("file", *LocInfoPath),
			("id", GenerateGatherManifestCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	return 0;
}

bool UGenerateGatherManifestCommandlet::ShouldRunInDryRun(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const
{
	// Runs so a dry run has manifests to read, and so its dependencies are checked against what this run gathered rather than
	// what was last submitted, which would raise false duplicate-key warnings
	return true;
}

