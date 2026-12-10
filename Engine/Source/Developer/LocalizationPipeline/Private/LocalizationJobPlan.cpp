// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationJobPlan.h"

#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationJobPlan, Log, All);
namespace LocalizationJobPlanPrivate
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

bool BuildJobPlan(const FBatchRequest& BatchRequest, const TArray<FString>& RequestedStepNames, FJobPlan& OutPlan)
{
	return BuildJobPlan(BuildLocalizationBatches(BatchRequest), BatchRequest.ProjectRoot, RequestedStepNames, OutPlan);
}

bool BuildJobPlan(const FBatchResult& InBatchResult, const FString& ProjectRoot, const TArray<FString>& RequestedStepNames, FJobPlan& OutPlan)
{
	OutPlan = FJobPlan();

	// A plugin whose descriptor could not be read is missing from the batches, so a plan made without it would leave
	// its translations out
	if (!InBatchResult.bSucceeded)
	{
		return false;
	}

	FBatchResult BatchResult = InBatchResult;
	OutPlan.PluginsAdded = MoveTemp(BatchResult.PluginsAdded);
	OutPlan.AdditionalPluginsToExclude = MoveTemp(BatchResult.AdditionalPluginsToExclude);

	if (BatchResult.Batches.IsEmpty())
	{
		UE_LOGF(LogLocalizationJobPlan, Warning, "No localization batches found from the parameters provided. Nothing will be localized.");
		return true;
	}

	for (FLocalizationBatch& Batch : BatchResult.Batches)
	{
		FPlannedBatch& PlannedBatch = OutPlan.Batches.AddDefaulted_GetRef();
		PlannedBatch.RootLocalizationTargetDirectory = ProjectRoot / Batch.LocalizationTargetDirectory;
		PlannedBatch.Batch = MoveTemp(Batch);

		// The batch's own directory, where its config files are, as UAT passes it (see GenerateProjectInfo)
		for (const FString& ProjectName : PlannedBatch.Batch.ProjectNames)
		{
			FProjectInfo ProjectInfo;
			if (!GenerateProjectInfo(PlannedBatch.RootLocalizationTargetDirectory, ProjectName, RequestedStepNames, ProjectInfo))
			{
				UE_LOGFMT(LogLocalizationJobPlan, Error, "Could not work out the localization steps for target '{targetName}' in '{batch}'.",
					("targetName", ProjectName),
					("batch", PlannedBatch.Batch.GetDisplayName()),
					("id", LocalizationJobPlanPrivate::LocalizationLogIdentifier)
				);
				return false;
			}

			PlannedBatch.ProjectInfos.Add(MoveTemp(ProjectInfo));
		}
	}

	// Flatten to the single ordered list the job is handed. Targets are visited batch by batch, and each
	// target's steps are already in running order, so the list is too.
	TArray<FString> TargetsWithWork;
	for (const FPlannedBatch& PlannedBatch : OutPlan.Batches)
	{
		for (const FProjectInfo& ProjectInfo : PlannedBatch.ProjectInfos)
		{
			TArray<FString> ConfigFiles = ProjectInfo.GetConfigFilesToRun(RequestedStepNames);
			if (ConfigFiles.IsEmpty())
			{
				UE_LOGF(LogLocalizationJobPlan, Display, "Localization target '%ls' has no config files for the requested steps and will be skipped.", *ProjectInfo.ProjectName);
				continue;
			}

			// Normalised before anything reads them: the config cache keys on the path as given, so an
			// absolute path and the engine-relative form of the same file become two entries, and every
			// access through the un-normalised one warns.
			for (FString& ConfigFile : ConfigFiles)
			{
				ConfigFile = FConfigCacheIni::NormalizeConfigIniPath(ConfigFile);
			}

			TargetsWithWork.Add(ProjectInfo.ProjectName);
			// Intentional, same as UAT (GetConfigFilesToRun per project): two targets of one name list the same files, and
			// both run them. Two targets of one name is a set-up error in either path, which neither works around.
			OutPlan.ConfigFilePaths.Append(MoveTemp(ConfigFiles));
		}
	}

	UE_LOGF(LogLocalizationJobPlan, Display, "Planned %d config file(s) across %d localization target(s): %ls",
		OutPlan.ConfigFilePaths.Num(), TargetsWithWork.Num(), *FString::Join(TargetsWithWork, TEXT(", ")));

	return true;
}

FString WriteConfigListFile(const TArray<FString>& ConfigFilePaths, const FString& SaveDirectory)
{
	if (!IFileManager::Get().MakeDirectory(*SaveDirectory, /*Tree*/true) && !IFileManager::Get().DirectoryExists(*SaveDirectory))
	{
		UE_LOGFMT(LogLocalizationJobPlan, Error, "Could not create the directory '{directory}' to write the config list into.",
			("directory", SaveDirectory),
			("id", LocalizationJobPlanPrivate::LocalizationLogIdentifier)
		);
		return FString();
	}

	const FString FilePath = SaveDirectory / FString::Printf(TEXT("ConfigList_%s.txt"), *FGuid::NewGuid().ToString());
	// Full paths, as UAT writes them: the plan's are relative to this process's base directory, which the process that
	// reads the list need not share. UTF-8 without a byte order mark, so a path that is not ASCII reads back the same.
	TArray<FString> FullConfigFilePaths;
	FullConfigFilePaths.Reserve(ConfigFilePaths.Num());
	for (const FString& ConfigFilePath : ConfigFilePaths)
	{
		FullConfigFilePaths.Add(FPaths::ConvertRelativePathToFull(ConfigFilePath));
	}

	if (!FFileHelper::SaveStringArrayToFile(FullConfigFilePaths, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOGFMT(LogLocalizationJobPlan, Error, "Could not write the config list '{filePath}'.",
			("filePath", FilePath),
			("id", LocalizationJobPlanPrivate::LocalizationLogIdentifier)
		);
		return FString();
	}

	return FilePath;
}

}
