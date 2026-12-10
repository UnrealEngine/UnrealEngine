// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationBatchBuilder.h"
#include "LocalizationProjectInfo.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** One batch and the targets within it, resolved to the config files each target runs. */
struct FPlannedBatch
{
	FLocalizationBatch Batch;

	/** Absolute path this batch's targets' relative paths are resolved against. */
	FString RootLocalizationTargetDirectory;

	TArray<FProjectInfo> ProjectInfos;
};

/** Everything a localization run needs, worked out before any of it happens. Separate from running because the
 * vendor layer and the steps need the same answers, and because a plan can be reported without doing anything. */
struct FJobPlan
{
	TArray<FPlannedBatch> Batches;

	/** Plugins that contributed a batch, and so may need their config files generated. */
	TSet<FString, FLocKeySetFuncs> PluginsAdded;

	/** Plugins asked for that turned out to have nothing to localize. */
	TSet<FString, FLocKeySetFuncs> AdditionalPluginsToExclude;

	/** Every config file to run, across every batch, in the order they must run. A target contributes nothing when
	 * none of the requested steps apply to it, which is how an import-only run skips gather-only targets. */
	TArray<FString> ConfigFilePaths;

	/** Whether any target has work to do at all. */
	bool IsEmpty() const
	{
		return ConfigFilePaths.IsEmpty();
	}
};

/** Works out which targets exist and which of their config files the requested steps need. Returns false, having
 * logged, when a target lacks a config file for a requested step; a target with nothing to contribute is skipped. */
UE_API bool BuildJobPlan(const FBatchRequest& BatchRequest, const TArray<FString>& RequestedStepNames, FJobPlan& OutPlan);

/** As above, against batches already worked out - for a caller that had to scan first to generate an auto-policy
 * plugin's config files. Saves repeating the plugin scan. */
UE_API bool BuildJobPlan(const FBatchResult& BatchResult, const FString& ProjectRoot, const TArray<FString>& RequestedStepNames, FJobPlan& OutPlan);

/** Writes a plan's config file list out for a process that takes -ConfigList. Only a gather needs this, since it
 * still runs in a separate editor. The name carries a GUID so concurrent runs do not overwrite each other.
 * Returns the written path, or empty on failure. */
UE_API FString WriteConfigListFile(const TArray<FString>& ConfigFilePaths, const FString& SaveDirectory);

}

#undef UE_API
