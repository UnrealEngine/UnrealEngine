// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationConfigFileWriter.h"
#include "LocalizationDescriptor.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** File extensions the localization pipeline reads and writes. */
namespace LocalizationFileExtensions
{
	inline const TCHAR* ConfigFile = TEXT(".ini");
	inline const TCHAR* Archive = TEXT(".archive");
	inline const TCHAR* Manifest = TEXT(".manifest");
	inline const TCHAR* PortableObject = TEXT(".po");
	inline const TCHAR* LocalizationResource = TEXT(".locres");
}

/** The suffix each step's config file carries, for a target split across one file per step. */
namespace ModularConfigSuffixes
{
	inline const TCHAR* Gather = TEXT("_Gather");
	inline const TCHAR* Export = TEXT("_Export");
	inline const TCHAR* Import = TEXT("_Import");
	inline const TCHAR* Compile = TEXT("_Compile");
	inline const TCHAR* GenerateReports = TEXT("_GenerateReports");
}

/** The step suffix a config file name carries, or empty when it is not a modular config. */
UE_API FString GetModularConfigSuffix(const FString& FileName);

/** Whether a config file name is one of a modular target's per-step files. */
UE_API bool IsModularConfigFile(const FString& FileName);

/** The [CommonSettings] every localization config file carries. */
struct FCommonSettingsParams
{
	TArray<FString> ManifestDependencies;
	FString SourcePath;
	FString DestinationPath;
	FString ManifestName;
	FString ArchiveName;
	FString ResourceName;
	FString PortableObjectName;
	bool bSkipSourceCheck = false;
	bool bValidateFormatPatterns = true;
	bool bValidateSafeWhitespace = false;
	bool bValidateRichTextTags = false;
	FString NativeCulture;
	TArray<FString> CulturesToGenerate;

	UE_API static FCommonSettingsParams MakeDefault(const FString& TargetName, const FString& TargetRootDirectory);
};

/** Gathers text from C++ and ini source. */
struct FGatherTextFromSourceParams
{
	TArray<FString> SearchDirectoryPaths;
	TArray<FString> ExcludePathFilters;
	TArray<FString> FileNameFilters;
	bool bShouldGatherFromEditorOnlyData = false;

	UE_API static FGatherTextFromSourceParams MakeDefault(const FString& TargetRootDirectory);
};

/** Gathers text from assets and maps. */
struct FGatherTextFromAssetsParams
{
	TArray<FString> IncludePathFilters;
	TArray<FString> ExcludePathFilters;
	TArray<FString> PackageFileNameFilters;
	TArray<FString> CollectionFilters;
	TArray<FString> WorldCollectionFilters;
	TArray<FString> IncludeClasses;
	TArray<FString> ExcludeClasses;
	bool bShouldIncludeDerivedClasses = false;
	bool bShouldExcludeDerivedClasses = false;
	bool bShouldGatherFromEditorOnlyData = false;
	bool bSkipGatherCache = false;

	UE_API static FGatherTextFromAssetsParams MakeDefault(const FString& TargetRootDirectory);
};

/** Gathers text from reflection metadata - the source of editor display names and tooltips. */
struct FGatherTextFromMetaDataParams
{
	TArray<FString> ModulesToPreload;
	TArray<FString> IncludePathFilters;
	TArray<FString> ExcludePathFilters;
	TArray<FString> FieldTypesToInclude;
	TArray<FString> FieldOwnerTypesToInclude;
	TArray<FString> InputKeys;
	TArray<FString> OutputKeys;
	TArray<FString> InputNamespaces;
	TArray<FString> OutputNamespaces;
	bool bShouldGatherFromEditorOnlyData = true;

	UE_API static FGatherTextFromMetaDataParams MakeDefault(const FString& TargetRootDirectory, ELocalizationTargetDescriptorLoadingPolicy::Type LoadingPolicy);
};

/** Reads .po files into the archives. */
struct FImportPortableObjectFilesParams
{
	FString LocalizedTextCollapseMode;
	FString POFormat;

	UE_API static FImportPortableObjectFilesParams MakeDefault();
};

/** Writes the archives back out as .po files. */
struct FExportPortableObjectFilesParams
{
	FString LocalizedTextCollapseMode;
	FString POFormat;
	bool bShouldPersistCommentsOnExport = true;
	bool bShouldAddSourceLocationsAsComments = true;

	UE_API static FExportPortableObjectFilesParams MakeDefault();
};

/** Word count and conflict reporting. */
struct FGenerateTextLocalizationReportParams
{
	bool bWordCountReport = false;
	FString WordCountReportName;
	bool bConflictReport = false;
	FString ConflictReportName;

	UE_API static FGenerateTextLocalizationReportParams MakeDefault(const FString& TargetName);
};

/** Builds a localization config file one step at a time. Steps are named GatherTextStep0, GatherTextStep1 and so
 * on and run in that numerical order, so the order sections are added here is the order the work happens in. */
class FLocalizationConfigFileBuilder
{
public:
	explicit FLocalizationConfigFileBuilder(FString FileName)
		: ConfigFile(MoveTemp(FileName))
	{
	}

	UE_API void AddCommonSettingsSection(const FCommonSettingsParams& Params);
	UE_API void AddGatherTextFromSourceSection(const FGatherTextFromSourceParams& Params);
	UE_API void AddGatherTextFromAssetsSection(const FGatherTextFromAssetsParams& Params);
	UE_API void AddGatherTextFromMetaDataSection(const FGatherTextFromMetaDataParams& Params);
	UE_API void AddGenerateGatherManifestSection();
	UE_API void AddGenerateGatherArchiveSection();
	UE_API void AddImportPortableObjectFilesSection(const FImportPortableObjectFilesParams& Params);
	UE_API void AddExportPortableObjectFilesSection(const FExportPortableObjectFilesParams& Params);
	UE_API void AddGenerateTextLocalizationResourceSection();
	UE_API void AddGenerateTextLocalizationReportSection(const FGenerateTextLocalizationReportParams& Params);

	FLocalizationConfigFile Get() const
	{
		return ConfigFile;
	}

private:
	/** Starts the next GatherTextStep section and records which commandlet it runs. */
	UE_API FConfigFileSection& AddStepSection(const TCHAR* CommandletClass);

	FLocalizationConfigFile ConfigFile;
	int32 StepCount = 0;
};

/** What a target's config files are being generated for. */
struct FConfigFileGeneratorParams
{
	/** Decides whether this target gathers source and assets, or reflection metadata. */
	ELocalizationTargetDescriptorLoadingPolicy::Type LoadingPolicy = ELocalizationTargetDescriptorLoadingPolicy::Never;

	FString TargetName;

	/** The target's root, which every path in the generated config is built from. */
	FString TargetRootDirectory;
};

/** Generates the five per-step config files for a target that has none of its own, so adding a plugin to the
 * gather needs nothing but a line in its .uplugin. */
UE_API TArray<FLocalizationConfigFile> GenerateDefaultSettingsConfigFiles(const FConfigFileGeneratorParams& Params);

/** Generates a target's config files from caller-supplied templates, substituting %LOCTARGETNAME% and
 * %LOCTARGETROOT%. This is how a project imposes its cultures and gather filters on every auto-generated
 * target at once. A template that could not be read is reported and skipped; the rest are still generated. */
UE_API TArray<FLocalizationConfigFile> GenerateConfigFilesFromTemplate(const FConfigFileGeneratorParams& Params, const TArray<FLocalizationConfigFile>& TemplateFiles);

}

#undef UE_API
