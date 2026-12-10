// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationGeneratedConfigs.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "LocalizationDescriptor.h"
#include "LocalizationPluginDiscovery.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"
#include "PluginDescriptor.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationGeneratedConfigs, Log, All);
namespace LocalizationGeneratedConfigsPrivate
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

FGeneratedConfigFiles::~FGeneratedConfigFiles()
{
	CleanUp();
}

bool FGeneratedConfigFiles::GenerateForPlugins(
	const FString& ProjectRoot,
	const FString& ProjectDirectory,
	const TSet<FString, FLocKeySetFuncs>& PluginNames,
	const TArray<FLocalizationConfigFile>& TemplateFiles)
{
	const double StartTime = FPlatformTime::Seconds();

	const FString PluginsRootDirectory = ProjectRoot / ProjectDirectory;

	// The same plugins the batches were made from, found the same way, so each name resolves to the plugin that made
	// its batch: the first of that name in UAT's order. Indexed once, as the caller has names, and resolving each by
	// re-walking the directories would be a scan per plugin.
	TArray<FDiscoveredPlugin> Plugins;
	bool bSucceeded = DiscoverPlugins(PluginsRootDirectory, TEXT("Plugins"), Plugins);

	TMap<FString, const FDiscoveredPlugin*> PluginsByName;
	PluginsByName.Reserve(Plugins.Num());
	for (const FDiscoveredPlugin& Plugin : Plugins)
	{
		if (!PluginsByName.Contains(Plugin.Name))
		{
			PluginsByName.Add(Plugin.Name, &Plugin);
		}
	}

	IFileManager& FileManager = IFileManager::Get();

	for (const FString& PluginName : PluginNames)
	{
		const FDiscoveredPlugin* const* FoundPlugin = PluginsByName.Find(PluginName);
		if (!FoundPlugin)
		{
			continue;
		}

		const FPluginDescriptor& PluginDescriptor = (*FoundPlugin)->Descriptor;
		const FString PluginDirectory = FPaths::GetPath((*FoundPlugin)->FilePath);

		for (const FLocalizationTargetDescriptor& Target : PluginDescriptor.LocalizationTargets)
		{
			if (Target.ConfigGenerationPolicy != ELocalizationConfigGenerationPolicy::Auto)
			{
				continue;
			}

			const FString PluginConfigLocalizationPath = PluginDirectory / TEXT("Config") / TEXT("Localization");
			if (!FileManager.DirectoryExists(*PluginConfigLocalizationPath))
			{
				UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Plugin '%ls' does not have a Config Localization folder. Creating '%ls'.", *PluginName, *PluginConfigLocalizationPath);
				FileManager.MakeDirectory(*PluginConfigLocalizationPath, /*Tree*/true);
				GeneratedDirectories.Add(PluginConfigLocalizationPath);
			}

			FConfigFileGeneratorParams GeneratorParams;
			GeneratorParams.LoadingPolicy = Target.LoadingPolicy;
			GeneratorParams.TargetName = Target.Name;

			// Paths in the generated config are relative to the project the gather runs from, not absolute,
			// so the same generated file means the same thing in any workspace.
			GeneratorParams.TargetRootDirectory = PluginDirectory;
			FPaths::MakePathRelativeTo(GeneratorParams.TargetRootDirectory, *(PluginsRootDirectory / TEXT("")));

			const bool bUseTemplates = !TemplateFiles.IsEmpty();
			const TArray<FLocalizationConfigFile> PluginConfigFiles = bUseTemplates
				? GenerateConfigFilesFromTemplate(GeneratorParams, TemplateFiles)
				: GenerateDefaultSettingsConfigFiles(GeneratorParams);

			// Intentional, same as UAT (AutoGeneratePluginLocalizationFiles): logged as an error, the target skipped, the run
			// goes on. Not silent - the error is in the log and fails the job that reads it. Failing the run here instead is a
			// change to make in both paths together.
			if (bUseTemplates && PluginConfigFiles.Num() != TemplateFiles.Num())
			{
				UE_LOGFMT(LogLocalizationGeneratedConfigs, Error, "1 or more localization config files failed to be auto generated for localization target '{targetName}'",
					("targetName", GeneratorParams.TargetName),
					("id", LocalizationGeneratedConfigsPrivate::LocalizationLogIdentifier)
				);
				continue;
			}

			// Intentional, same as UAT: each file is named as its template is. A template with no step suffix therefore makes
			// <Target>.ini, which planning then prefers to modular configs, in UAT too: templates must carry step suffixes.
			for (const FLocalizationConfigFile& PluginConfigFile : PluginConfigFiles)
			{
				const FString SaveFilePath = PluginConfigLocalizationPath / PluginConfigFile.GetName();

				// A config file already on disk is the user's, and clean-up would delete it afterwards. That includes one
				// another run in this workspace is generating, as in UAT: one run per workspace at a time.
				if (FileManager.FileExists(*SaveFilePath))
				{
					UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Plugin localization target '%ls' in plugin '%ls' already contains localization config file '%ls'. The file will not be auto-generated.", *Target.Name, *PluginName, *SaveFilePath);
					continue;
				}

				UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Auto generating localization config file '%ls' for localization target '%ls' in plugin '%ls'.", *SaveFilePath, *Target.Name, *PluginName);

				// Recorded before the write, so a write that fails part-way still leaves the file tracked
				// for clean-up rather than stranded.
				GeneratedFiles.Add(SaveFilePath);

				if (!PluginConfigFile.Write(SaveFilePath))
				{
					bSucceeded = false;
				}
			}
		}
	}

	UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Generating localization config files for %d plugins took %.2f seconds.", PluginNames.Num(), FPlatformTime::Seconds() - StartTime);
	return bSucceeded;
}

void FGeneratedConfigFiles::CleanUp()
{
	IFileManager& FileManager = IFileManager::Get();

	if (!GeneratedFiles.IsEmpty())
	{
		UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Cleaning up auto-generated files.");

		// One that could not be deleted is kept, so a later clean-up can try it again and it is not forgotten on disk
		TArray<FString> FilesNotDeleted;
		for (const FString& GeneratedFile : GeneratedFiles)
		{
			if (FileManager.FileExists(*GeneratedFile))
			{
				UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Deleting auto-generated file '%ls'", *GeneratedFile);
				if (!FileManager.Delete(*GeneratedFile, /*RequireExists*/false, /*EvenReadOnly*/true))
				{
					UE_LOGF(LogLocalizationGeneratedConfigs, Warning, "Could not delete the auto-generated file '%ls'; delete it by hand.", *GeneratedFile);
					FilesNotDeleted.Add(GeneratedFile);
				}
			}
		}
		GeneratedFiles = MoveTemp(FilesNotDeleted);
		UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Finished cleaning up all auto-generated files.");
	}

	if (!GeneratedDirectories.IsEmpty())
	{
		UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Cleaning up auto-generated directories.");
		for (const FString& GeneratedDirectory : GeneratedDirectories)
		{
			if (FileManager.DirectoryExists(*GeneratedDirectory))
			{
				UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Deleting auto-generated directory '%ls'.", *GeneratedDirectory);

				// Not recursive, matching what this replaces: a directory that gained anything besides the
				// generated configs is someone else's and is left alone.
				FileManager.DeleteDirectory(*GeneratedDirectory, /*RequireExists*/false, /*Tree*/false);
			}
		}
		GeneratedDirectories.Reset();
		UE_LOGF(LogLocalizationGeneratedConfigs, Display, "Finished cleaning up auto-generated directories.");
	}
}

}
