// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationBatchBuilder.h"

#include "HAL/FileManager.h"
#include "LocalizationDescriptor.h"
#include "LocalizationPluginDiscovery.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"
#include "PluginDescriptor.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationBatches, Log, All);
namespace LocalizationBatchesPrivate
{
	static constexpr int32 LocalizationLogIdentifier = 304;

	/** Paths here end up in revision control commands, which want forward slashes whatever the platform. */
	static FString MakeRootRelativePath(const FString& AbsolutePath, const FString& ProjectRoot)
	{
		FString RelativePath = AbsolutePath;
		FPaths::MakePathRelativeTo(RelativePath, *(ProjectRoot / TEXT("")));
		return RelativePath.Replace(TEXT("\\"), TEXT("/"));
	}

	/** Plugin names are matched as UAT matches them, case-sensitively, so both select the same plugins. */
	static bool ContainsPluginName(const TArray<FString>& PluginNames, const FString& PluginName)
	{
		return PluginNames.ContainsByPredicate([&PluginName](const FString& Candidate) { return Candidate.Equals(PluginName, ESearchCase::CaseSensitive); });
	}
}

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** Adds a batch for every platform extension that declares localization targets of its own. */
	static void AddPlatformBatches(const FBatchRequest& Request, TArray<FLocalizationBatch>& OutBatches)
	{
		const FString PlatformsRootDirectory = Request.ProjectRoot / Request.ProjectDirectory / TEXT("Platforms");

		// Platforms/<Platform> only, not the ones under Restricted, and a directory that cannot be listed adds nothing:
		// both exactly as UAT's AddPlatformLocalizationBatches does
		IFileManager::Get().IterateDirectory(*PlatformsRootDirectory, [&Request, &OutBatches](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
		{
			if (!bIsDirectory)
			{
				return true;
			}

			TArray<FString> PlatformTargetNames = GetLocalizationTargetsFromDirectory(FString(FilenameOrDirectory) / TEXT("Config") / TEXT("Localization"));
			if (PlatformTargetNames.IsEmpty())
			{
				return true;
			}

			FLocalizationBatch& Batch = OutBatches.AddDefaulted_GetRef();
			Batch.ProjectDirectory = Request.ProjectDirectory;
			Batch.LocalizationTargetDirectory = LocalizationBatchesPrivate::MakeRootRelativePath(FilenameOrDirectory, Request.ProjectRoot);
			Batch.ProjectNames = MoveTemp(PlatformTargetNames);

			return true;
		});
	}

	/** Adds a batch for every plugin that passes the filters and declares localization targets to gather. */
	static void AddPluginBatches(const FBatchRequest& Request, FBatchResult& OutResult)
	{
		TArray<FDiscoveredPlugin> Plugins;
		OutResult.bSucceeded &= DiscoverPlugins(Request.ProjectRoot / Request.ProjectDirectory, TEXT("Plugins"), Plugins);

		TArray<FString> AvailablePluginNames;
		for (const FDiscoveredPlugin& Plugin : Plugins)
		{
			const FString& PluginName = Plugin.Name;
			const FString& PluginFilePath = Plugin.FilePath;
			const FPluginDescriptor& PluginDescriptor = Plugin.Descriptor;
			AvailablePluginNames.Add(PluginName);

			const bool bShouldIncludePlugin = (Request.IncludePlugins.IsEmpty() || LocalizationBatchesPrivate::ContainsPluginName(Request.IncludePlugins, PluginName))
				&& !LocalizationBatchesPrivate::ContainsPluginName(Request.ExcludePlugins, PluginName);
			if (!bShouldIncludePlugin)
			{
				continue;
			}

			if (PluginDescriptor.LocalizationTargets.IsEmpty())
			{
				continue;
			}

			// A target set to Never has no config files and generates none, so it takes no part in a gather.
			TArray<FString> PluginTargetNames;
			for (const FLocalizationTargetDescriptor& LocalizationTarget : PluginDescriptor.LocalizationTargets)
			{
				if (LocalizationTarget.ConfigGenerationPolicy != ELocalizationConfigGenerationPolicy::Never)
				{
					PluginTargetNames.Add(LocalizationTarget.Name);
				}
			}

			if (PluginTargetNames.IsEmpty())
			{
				// Declared targets, but none that participate - so this plugin does not have to be included.
				OutResult.AdditionalPluginsToExclude.Add(PluginName);
				continue;
			}

			FLocalizationBatch& Batch = OutResult.Batches.AddDefaulted_GetRef();
			Batch.ProjectDirectory = Request.ProjectDirectory;
			Batch.LocalizationTargetDirectory = LocalizationBatchesPrivate::MakeRootRelativePath(FPaths::GetPath(PluginFilePath), Request.ProjectRoot);
			Batch.RemoteFilenamePrefix = PluginName;
			Batch.ProjectNames = MoveTemp(PluginTargetNames);

			OutResult.PluginsAdded.Add(PluginName);
		}

		// An explicit include list that names something we did not batch is worth saying out loud: either the
		// name is wrong, or the plugin is not set up for localization and does not need enabling later.
		for (const FString& PluginName : Request.IncludePlugins)
		{
			if (!LocalizationBatchesPrivate::ContainsPluginName(AvailablePluginNames, PluginName))
			{
				UE_LOGFMT(LogLocalizationBatches, Warning, "The plugin '{pluginName}' specified by IncludePlugins wasn't found and will be skipped.",
					("pluginName", PluginName),
					("id", LocalizationBatchesPrivate::LocalizationLogIdentifier)
				);
			}
			else if (!OutResult.PluginsAdded.Contains(PluginName))
			{
				OutResult.AdditionalPluginsToExclude.Add(PluginName);
			}
		}

		for (const FString& PluginName : OutResult.AdditionalPluginsToExclude)
		{
			UE_LOGF(LogLocalizationBatches, Display, "The plugin '%ls' has no localization targets that need localizing and will be skipped.", *PluginName);
		}
	}
}

FBatchResult BuildLocalizationBatches(const FBatchRequest& Request)
{
	FBatchResult Result;

	if (!Request.ProjectNames.IsEmpty())
	{
		FLocalizationBatch& Batch = Result.Batches.AddDefaulted_GetRef();
		Batch.ProjectDirectory = Request.ProjectDirectory;
		Batch.LocalizationTargetDirectory = Request.ProjectDirectory;
		Batch.ProjectNames = Request.ProjectNames;
	}

	if (Request.bIncludePlatforms)
	{
		Private::AddPlatformBatches(Request, Result.Batches);
	}

	if (Request.bIncludePlugins)
	{
		Private::AddPluginBatches(Request, Result);
	}

	return Result;
}

TSet<FString> GetPluginNamesUnderDirectory(const FString& PluginDirectory, const FString& PluginRoot)
{
	TSet<FString> PluginNames;

	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*PluginDirectory) || !FileManager.DirectoryExists(*PluginRoot))
	{
		return PluginNames;
	}

	// Only look below the root, so a caller passing a path that escapes the project gets nothing rather
	// than a scan of somewhere it did not mean.
	if (!FPaths::IsUnderDirectory(PluginDirectory, PluginRoot))
	{
		return PluginNames;
	}

	// The same path under each of the root's extension directories too, as UAT resolves it
	FString RelativePluginDirectory = PluginDirectory;
	FPaths::MakePathRelativeTo(RelativePluginDirectory, *(PluginRoot / TEXT("")));

	TArray<FDiscoveredPlugin> Plugins;
	DiscoverPlugins(PluginRoot, RelativePluginDirectory, Plugins);
	for (const FDiscoveredPlugin& Plugin : Plugins)
	{
		PluginNames.Add(Plugin.Name);
	}

	return PluginNames;
}

}
