// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** One target's import/export settings, read from its config. Needed before any step runs, because a download
 * has to know which cultures to ask for and where to put the .po files. */
struct FProjectImportExportInfo
{
	/** Where this target's gathered data lives, relative to the root working directory. Downloads are placed and uploads
	 * read here, as UAT does: a config whose import reads from a different SourcePath does not import what was
	 * downloaded. Only [CommonSettings] is read, with no placeholder expanded and no per-step override applied. */
	FString DestinationPath;

	/** File name of this target's manifest. */
	FString ManifestName;

	/** File name of this target's archives. */
	FString ArchiveName;

	/** File name of this target's portable object files. */
	FString PortableObjectName;

	/** The culture this target's source text is authored in. */
	FString NativeCulture;

	/** The cultures this target is translated into. */
	TArray<FString> CulturesToGenerate;

	/** Whether import and export put each culture in a directory of its own. */
	bool bUseCultureDirectory = true;

	/** Platforms this target has split its data into sub-folders for. @see CalculateSplitPlatformNames */
	TArray<FString> SplitPlatformNames;

	/** Finds which platforms this target has split sub-folders for by looking at disk: the config says whether
	 * splitting is on, not which platforms were split. */
	UE_API void CalculateSplitPlatformNames(const FString& RootWorkingDirectory);

	/**
	 * Where one culture's .po file lives, for this target's layout.
	 * @param Platform Empty for the target's own file, or the name of a split platform's sub-folder.
	 */
	UE_API FString GetPortableObjectFilePath(const FString& RootWorkingDirectory, const FString& Culture, const FString& Platform = FString()) const;

	/** Every translated .po this target has. The native culture is excluded: it holds the source text, which is
	 * sent for translation rather than fetched back. */
	UE_API TArray<FString> EnumerateTranslatedPortableObjectFilePaths(const FString& RootWorkingDirectory) const;
};

/** The step name a single-file config is recorded under, standing in for every step it declares. */
inline const TCHAR* MonolithicStepName = TEXT("Monolithic");

/** One step of a localization target, and the config file that drives it. */
struct FProjectStepInfo
{
	/** Gather, Import, Export, Compile, GenerateReports, or Monolithic for a single-file config. */
	FString Name;

	/** Absolute path to this step's config file. */
	FString ConfigFilePath;
};

/** A localization target: its steps, in the order they have to run, and its import/export settings. */
struct FProjectInfo
{
	FString ProjectName;

	/** This target's steps, ordered so that running them in sequence is correct. */
	TArray<FProjectStepInfo> LocalizationSteps;

	/** Settings the PO import process works from, or unset when this target has no import step. */
	FProjectImportExportInfo ImportInfo;
	bool bHasImportInfo = false;

	/** Settings the PO export process works from, or unset when this target has no export step. */
	FProjectImportExportInfo ExportInfo;
	bool bHasExportInfo = false;

	/** The config files for whichever requested steps this target has. A monolithic target contributes its single
	 * file whenever any config-driven step is requested. */
	UE_API TArray<FString> GetConfigFilesToRun(const TArray<FString>& RequestedStepNames) const;
};

/** Targets sharing a working directory and a vendor file-name prefix. Engine, game, each platform extension and
 * each localizable plugin are separate batches. */
struct FLocalizationBatch
{
	/** Project directory these targets belong to, relative to the project root. */
	FString ProjectDirectory;

	/** Directory holding these targets' Config/Localization and Content/Localization, relative to the project root. */
	FString LocalizationTargetDirectory;

	/** Prefix for this batch's file names at the vendor, which is how one vendor project holds several batches. */
	FString RemoteFilenamePrefix;

	FString GetDisplayName() const
	{
		return RemoteFilenamePrefix.IsEmpty() ? LocalizationTargetDirectory : RemoteFilenamePrefix;
	}

	TArray<FString> ProjectNames;
};

/** Works out which config files a target runs and reads its import/export settings, handling both shapes still in
 * use - one config per step, or a single monolithic config. Returns false, having logged, when a requested step
 * has no config file, which is a mis-set-up target rather than one with nothing to do. A monolithic config must carry
 * the import and export settings, as UAT requires. RootWorkingDirectory is where the config files are, which for a
 * plugin is the plugin rather than the project its paths are relative to; UAT passes the same. */
UE_API bool GenerateProjectInfo(const FString& RootWorkingDirectory, const FString& ProjectName, const TArray<FString>& RequestedStepNames, FProjectInfo& OutProjectInfo);

/** Reads one config file's [CommonSettings] into import/export settings. False, having logged, if a required key is missing. */
UE_API bool GenerateProjectImportExportInfo(const FString& RootWorkingDirectory, const FString& ConfigFilePath, FProjectImportExportInfo& OutInfo);

/** Lists a Config/Localization directory's target names, stripping the per-step suffix so a modular target's five
 * files collapse back to one name. */
UE_API TArray<FString> GetLocalizationTargetsFromDirectory(const FString& ConfigDirectory);

}

#undef UE_API
