// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationProjectInfo.h"

#include "LocalizationStepPhase.h"

#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationPipeline, Log, All);
namespace LocalizationPipelinePrivate
{
	// Shared with the rest of the pipeline so Horde matches issues from job preparation the same way it
	// matches them from the steps themselves.
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** The per-step config file suffixes, in the order the steps have to run. */
	static const TCHAR* StepSuffixes[] =
	{
		TEXT("Gather"),
		TEXT("Import"),
		TEXT("Export"),
		TEXT("Compile"),
		TEXT("GenerateReports"),
	};

	/** Every value of an array key in [CommonSettings], whether written as Key=Value or +Key=Value. Exactly what UAT's
	 * reader takes (ConfigFile.cs handles only +, - and !): a .Key= line is ignored by both. The file is read without
	 * the engine's symbol commands, under which a repeated Key= would replace rather than add, and localization
	 * configs write their arrays that way. */
	static int32 GetArray(const FConfigFile& ConfigFile, const TCHAR* Key, TArray<FString>& OutValues)
	{
		OutValues.Reset();
		if (const FConfigSection* Section = ConfigFile.FindSection(TEXT("CommonSettings")))
		{
			const FString AddedKey = FString(TEXT("+")) + Key;
			for (const TPair<FName, FConfigValue>& Pair : *Section)
			{
				if (Pair.Key == Key || Pair.Key == *AddedKey)
				{
					OutValues.Add(Pair.Value.GetValue());
				}
			}
		}
		return OutValues.Num();
	}

	/** Reads a key that a localization config file is required to have. From [CommonSettings] only, as UAT reads it:
	 * a step section that overrides it does not change where the vendor reads and writes. */
	static bool GetRequiredString(const FConfigFile& ConfigFile, const TCHAR* Key, const FString& ConfigFilePath, FString& OutValue)
	{
		if (ConfigFile.GetString(TEXT("CommonSettings"), Key, OutValue))
		{
			return true;
		}

		UE_LOGFMT(LogLocalizationPipeline, Error, "Failed to find a required config key! Section: 'CommonSettings', Key: '{key}', File: '{configFile}'",
			("key", Key),
			("configFile", ConfigFilePath),
			("id", LocalizationPipelinePrivate::LocalizationLogIdentifier)
		);
		return false;
	}
}

void FProjectImportExportInfo::CalculateSplitPlatformNames(const FString& RootWorkingDirectory)
{
	SplitPlatformNames.Reset();

	// A target that puts every culture in one file never splits by platform either.
	if (!bUseCultureDirectory)
	{
		return;
	}

	const FString PlatformSourceDirectory = RootWorkingDirectory / DestinationPath / FPaths::GetPlatformLocalizationFolderName();

	IFileManager::Get().IterateDirectory(*PlatformSourceDirectory, [this](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
	{
		if (bIsDirectory)
		{
			SplitPlatformNames.Add(FPaths::GetCleanFilename(FilenameOrDirectory));
		}
		return true;
	});
}

// DestinationPath as written, as UAT uses it: SourcePath is not read, and no placeholder is expanded. A config that needs
// either has to give the vendor's path as its DestinationPath.
FString FProjectImportExportInfo::GetPortableObjectFilePath(const FString& RootWorkingDirectory, const FString& Culture, const FString& Platform) const
{
	FString Directory = RootWorkingDirectory / DestinationPath;

	if (!Platform.IsEmpty())
	{
		Directory = Directory / FPaths::GetPlatformLocalizationFolderName() / Platform;
	}

	if (bUseCultureDirectory)
	{
		Directory = Directory / Culture;
	}

	return Directory / PortableObjectName;
}

TArray<FString> FProjectImportExportInfo::EnumerateTranslatedPortableObjectFilePaths(const FString& RootWorkingDirectory) const
{
	TArray<FString> FilePaths;
	FilePaths.Reserve(CulturesToGenerate.Num() * (SplitPlatformNames.Num() + 1));

	for (const FString& Culture : CulturesToGenerate)
	{
		// The native culture holds the source text, so there is nothing to fetch back for it.
		if (Culture == NativeCulture)
		{
			continue;
		}

		FilePaths.Add(GetPortableObjectFilePath(RootWorkingDirectory, Culture));
		for (const FString& Platform : SplitPlatformNames)
		{
			FilePaths.Add(GetPortableObjectFilePath(RootWorkingDirectory, Culture, Platform));
		}
	}

	return FilePaths;
}

TArray<FString> FProjectInfo::GetConfigFilesToRun(const TArray<FString>& RequestedStepNames) const
{
	// A monolithic config declares every step in one file, so it cannot be selected by step; it contributes whenever
	// any config-driven step is asked for and the job filters within it by phase. Otherwise an import-only run would
	// skip the target entirely, which looks exactly like a target with nothing new to import.
	// The reports count as well: the job runs a monolithic config's report step when they are asked for
	const bool bWantsAnyConfigDrivenStep = RequestedStepNames.ContainsByPredicate(IsConfigDrivenStep)
		|| RequestedStepNames.Contains(TEXT("GenerateReports"));

	// A gather writes the reports itself, at the end of its own config, so asking for both does not run them twice: UAT
	// drops GenerateReports when Gather is asked for
	const bool bWantsGather = RequestedStepNames.Contains(TEXT("Gather"));

	TArray<FString> ConfigFiles;
	for (const FProjectStepInfo& Step : LocalizationSteps)
	{
		// Whatever the gather config holds, as UAT drops the step without looking: a gather config without a report step
		// writes no reports in either path
		if (bWantsGather && Step.Name == TEXT("GenerateReports"))
		{
			continue;
		}

		// Naming the step directly still works, for a caller that knows it is dealing with one.
		const bool bIsRequested = RequestedStepNames.Contains(Step.Name)
			|| (Step.Name == MonolithicStepName && bWantsAnyConfigDrivenStep);

		if (bIsRequested)
		{
			ConfigFiles.Add(Step.ConfigFilePath);
		}
	}
	return ConfigFiles;
}

bool GenerateProjectInfo(const FString& RootWorkingDirectory, const FString& ProjectName, const TArray<FString>& RequestedStepNames, FProjectInfo& OutProjectInfo)
{
	OutProjectInfo = FProjectInfo();
	OutProjectInfo.ProjectName = ProjectName;

	IFileManager& FileManager = IFileManager::Get();

	// A monolithic config declares every step in one file, so finding one settles which shape this target is.
	const FString MonolithicConfigFile = RootWorkingDirectory / FString::Printf(TEXT("Config/Localization/%s.ini"), *ProjectName);
	if (FileManager.FileExists(*MonolithicConfigFile))
	{
		OutProjectInfo.LocalizationSteps.Add(FProjectStepInfo{ MonolithicStepName, MonolithicConfigFile });

		// Required, as UAT requires it: a monolithic config is a full target, so it carries the import and export settings
		if (!GenerateProjectImportExportInfo(RootWorkingDirectory, MonolithicConfigFile, OutProjectInfo.ImportInfo))
		{
			return false;
		}
		OutProjectInfo.bHasImportInfo = true;

		// One config file means one set of settings, used for both directions.
		OutProjectInfo.ExportInfo = OutProjectInfo.ImportInfo;
		OutProjectInfo.bHasExportInfo = true;

		return true;
	}

	for (const TCHAR* StepSuffix : Private::StepSuffixes)
	{
		const FString ModularConfigFile = RootWorkingDirectory / FString::Printf(TEXT("Config/Localization/%s_%s.ini"), *ProjectName, StepSuffix);

		if (FileManager.FileExists(*ModularConfigFile))
		{
			OutProjectInfo.LocalizationSteps.Add(FProjectStepInfo{ StepSuffix, ModularConfigFile });

			if (FCString::Strcmp(StepSuffix, TEXT("Import")) == 0)
			{
				if (!GenerateProjectImportExportInfo(RootWorkingDirectory, ModularConfigFile, OutProjectInfo.ImportInfo))
				{
					return false;
				}
				OutProjectInfo.bHasImportInfo = true;
			}
			else if (FCString::Strcmp(StepSuffix, TEXT("Export")) == 0)
			{
				if (!GenerateProjectImportExportInfo(RootWorkingDirectory, ModularConfigFile, OutProjectInfo.ExportInfo))
				{
					return false;
				}
				OutProjectInfo.bHasExportInfo = true;
			}

			continue;
		}

		// A step is required when it was asked for, or when another requested step needs the settings this
		// one's config carries: a download needs the import settings, and an upload the export settings.
		bool bIsRequired = false;
		if (FCString::Strcmp(StepSuffix, TEXT("Gather")) == 0)
		{
			bIsRequired = RequestedStepNames.Contains(TEXT("Gather"));
		}
		else if (FCString::Strcmp(StepSuffix, TEXT("Import")) == 0)
		{
			bIsRequired = RequestedStepNames.Contains(TEXT("Import")) || RequestedStepNames.Contains(TEXT("Download"));
		}
		else if (FCString::Strcmp(StepSuffix, TEXT("Export")) == 0)
		{
			bIsRequired = RequestedStepNames.Contains(TEXT("Gather")) || RequestedStepNames.Contains(TEXT("Upload"));
		}
		else if (FCString::Strcmp(StepSuffix, TEXT("Compile")) == 0)
		{
			bIsRequired = RequestedStepNames.Contains(TEXT("Compile"));
		}

		if (bIsRequired)
		{
			UE_LOGFMT(LogLocalizationPipeline, Error, "Failed to find a required config file! '{configFile}'",
				("configFile", ModularConfigFile),
				("id", LocalizationPipelinePrivate::LocalizationLogIdentifier)
			);
			return false;
		}
	}

	return true;
}

bool GenerateProjectImportExportInfo(const FString& RootWorkingDirectory, const FString& ConfigFilePath, FProjectImportExportInfo& OutInfo)
{
	OutInfo = FProjectImportExportInfo();

	// Read the file on its own rather than through GConfig: this runs while preparing the job, and loading
	// these into the global config cache would leave the steps reading a file someone else had already
	// combined with the platform hierarchy.
	FConfigFile ConfigFile;
	ConfigFile.Read(ConfigFilePath);
	if (ConfigFile.IsEmpty())
	{
		UE_LOGFMT(LogLocalizationPipeline, Error, "Failed to read the localization config file '{configFile}'.",
			("configFile", ConfigFilePath),
			("id", LocalizationPipelinePrivate::LocalizationLogIdentifier)
		);
		return false;
	}

	if (!Private::GetRequiredString(ConfigFile, TEXT("DestinationPath"), ConfigFilePath, OutInfo.DestinationPath)
		|| !Private::GetRequiredString(ConfigFile, TEXT("ManifestName"), ConfigFilePath, OutInfo.ManifestName)
		|| !Private::GetRequiredString(ConfigFile, TEXT("ArchiveName"), ConfigFilePath, OutInfo.ArchiveName)
		|| !Private::GetRequiredString(ConfigFile, TEXT("PortableObjectName"), ConfigFilePath, OutInfo.PortableObjectName)
		|| !Private::GetRequiredString(ConfigFile, TEXT("NativeCulture"), ConfigFilePath, OutInfo.NativeCulture))
	{
		return false;
	}

	if (Private::GetArray(ConfigFile, TEXT("CulturesToGenerate"), OutInfo.CulturesToGenerate) == 0)
	{
		UE_LOGFMT(LogLocalizationPipeline, Error, "Failed to find a required config key! Section: 'CommonSettings', Key: 'CulturesToGenerate', File: '{configFile}'",
			("configFile", ConfigFilePath),
			("id", LocalizationPipelinePrivate::LocalizationLogIdentifier)
		);
		return false;
	}

	// bUseCultureDirectory is optional, default is true
	if (!ConfigFile.GetBool(TEXT("CommonSettings"), TEXT("bUseCultureDirectory"), OutInfo.bUseCultureDirectory))
	{
		OutInfo.bUseCultureDirectory = true;
	}

	// Known limit kept from UAT, which resolves this the same way: for a plugin, this root is the plugin and DestinationPath
	// is project-relative, so its split platforms are not found. Fixing it changes what is transferred, so both change together.
	OutInfo.CalculateSplitPlatformNames(RootWorkingDirectory);
	return true;
}

TArray<FString> GetLocalizationTargetsFromDirectory(const FString& ConfigDirectory)
{
	TArray<FString> LocalizationTargets;

	// Intentional, same as UAT (GetLocalizationTargetsFromDirectory): every file in the directory names a target. A
	// directory that also holds other configs, such as generated dialogue ones, breaks UAT the same way, so they must
	// live elsewhere.
	IFileManager::Get().IterateDirectory(*ConfigDirectory, [&LocalizationTargets](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
	{
		if (bIsDirectory)
		{
			return true;
		}

		// A modular target has one config file per step, so strip the suffix to get back to the one target name. Every
		// matching suffix, as UAT strips them, so "Foo_Import_Gather" becomes "Foo": a target name must not end in a step.
		FString LocalizationTarget = FPaths::GetBaseFilename(FilenameOrDirectory);
		for (const TCHAR* StepSuffix : Private::StepSuffixes)
		{
			const FString SuffixWithSeparator = FString(TEXT("_")) + StepSuffix;
			if (LocalizationTarget.EndsWith(SuffixWithSeparator, ESearchCase::CaseSensitive))
			{
				LocalizationTarget.LeftChopInline(SuffixWithSeparator.Len());
			}
		}

		// Case-sensitive, as UAT's: "Game" and "game" are two targets to it
		if (!LocalizationTargets.ContainsByPredicate([&LocalizationTarget](const FString& Existing) { return Existing.Equals(LocalizationTarget, ESearchCase::CaseSensitive); }))
		{
			LocalizationTargets.Add(MoveTemp(LocalizationTarget));
		}
		return true;
	});

	return LocalizationTargets;
}

}
