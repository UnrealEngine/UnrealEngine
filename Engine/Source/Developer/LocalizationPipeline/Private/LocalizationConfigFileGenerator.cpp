// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationConfigFileGenerator.h"

#include "Logging/LogMacros.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationConfigGenerator, Log, All);

namespace UE::Localization::Pipeline
{

namespace Private
{
	static const TCHAR* ModularSuffixes[] =
	{
		ModularConfigSuffixes::Gather,
		ModularConfigSuffixes::Import,
		ModularConfigSuffixes::Export,
		ModularConfigSuffixes::Compile,
		ModularConfigSuffixes::GenerateReports,
	};

	/** The config file name for one step of a target. */
	static FString MakeStepConfigFileName(const FString& TargetName, const TCHAR* StepSuffix)
	{
		return TargetName + StepSuffix + LocalizationFileExtensions::ConfigFile;
	}
}

FString GetModularConfigSuffix(const FString& FileName)
{
	const FString BaseFileName = FPaths::GetBaseFilename(FileName);
	for (const TCHAR* Suffix : Private::ModularSuffixes)
	{
		if (BaseFileName.EndsWith(Suffix, ESearchCase::CaseSensitive))
		{
			return Suffix;
		}
	}
	return FString();
}

bool IsModularConfigFile(const FString& FileName)
{
	return !GetModularConfigSuffix(FileName).IsEmpty();
}

FCommonSettingsParams FCommonSettingsParams::MakeDefault(const FString& TargetName, const FString& TargetRootDirectory)
{
	FCommonSettingsParams Params;

	// Every target depends on the engine's own text, so that a string already translated there is not
	// gathered and translated a second time here. Relative to the project, which assumes it sits beside the engine,
	// as UAT's generator assumes.
	Params.ManifestDependencies.Add(FPaths::Combine(TEXT(".."), TEXT("Engine"), TEXT("Content"), TEXT("Localization"), TEXT("Engine"), FString(TEXT("Engine")) + LocalizationFileExtensions::Manifest));
	Params.ManifestDependencies.Add(FPaths::Combine(TEXT(".."), TEXT("Engine"), TEXT("Content"), TEXT("Localization"), TEXT("Editor"), FString(TEXT("Editor")) + LocalizationFileExtensions::Manifest));

	Params.SourcePath = FPaths::Combine(TargetRootDirectory, TEXT("Content"), TEXT("Localization"), TargetName);
	Params.DestinationPath = Params.SourcePath;
	Params.ManifestName = TargetName + LocalizationFileExtensions::Manifest;
	Params.ArchiveName = TargetName + LocalizationFileExtensions::Archive;
	Params.PortableObjectName = TargetName + LocalizationFileExtensions::PortableObject;
	Params.ResourceName = TargetName + LocalizationFileExtensions::LocalizationResource;

	Params.NativeCulture = TEXT("en");
	Params.CulturesToGenerate = {
		TEXT("en"), TEXT("fr"), TEXT("de"), TEXT("pl"), TEXT("es-419"), TEXT("es"), TEXT("pt-BR"),
		TEXT("it"), TEXT("ru"), TEXT("ko"), TEXT("tr"), TEXT("ar"), TEXT("ja"), TEXT("zh-Hans")
	};
	Params.CulturesToGenerate.Sort();

	Params.bSkipSourceCheck = false;
	Params.bValidateFormatPatterns = true;
	Params.bValidateSafeWhitespace = true;
	Params.bValidateRichTextTags = true;

	return Params;
}

FGatherTextFromSourceParams FGatherTextFromSourceParams::MakeDefault(const FString& TargetRootDirectory)
{
	FGatherTextFromSourceParams Params;

	Params.SearchDirectoryPaths.Add(FPaths::Combine(TargetRootDirectory, TEXT("Source")));
	Params.SearchDirectoryPaths.Add(FPaths::Combine(TargetRootDirectory, TEXT("Config")));

	// The localization configs themselves are ini files under a searched directory, so without this the
	// gather would harvest text out of its own settings.
	Params.ExcludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Config"), TEXT("Localization"), TEXT("*")));

	Params.FileNameFilters = { TEXT("*.h"), TEXT("*.cpp"), TEXT("*.inl"), TEXT("*.ini") };
	Params.bShouldGatherFromEditorOnlyData = false;

	return Params;
}

FGatherTextFromAssetsParams FGatherTextFromAssetsParams::MakeDefault(const FString& TargetRootDirectory)
{
	FGatherTextFromAssetsParams Params;

	Params.IncludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Content"), TEXT("*")));

	// Localization output, localized asset overrides, developer scratch content and test content are all
	// either this target's own product or not shipped, so none of it is a source of text.
	Params.ExcludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Content"), TEXT("Localization"), TEXT("*")));
	Params.ExcludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Content"), TEXT("L10N"), TEXT("*")));
	Params.ExcludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Content"), TEXT("Developers"), TEXT("*")));
	Params.ExcludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Content"), TEXT("*Test"), TEXT("*")));

	Params.PackageFileNameFilters = { TEXT("*.umap"), TEXT("*.uasset") };

	Params.bShouldExcludeDerivedClasses = false;
	Params.bShouldGatherFromEditorOnlyData = false;
	Params.bSkipGatherCache = false;

	return Params;
}

FGatherTextFromMetaDataParams FGatherTextFromMetaDataParams::MakeDefault(const FString& TargetRootDirectory, const ELocalizationTargetDescriptorLoadingPolicy::Type LoadingPolicy)
{
	FGatherTextFromMetaDataParams Params;

	Params.IncludePathFilters.Add(FPaths::Combine(TargetRootDirectory, TEXT("Source"), TEXT("*")));

	if (LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::PropertyNames)
	{
		Params.InputKeys.Add(TEXT("DisplayName"));
		Params.OutputKeys.Add(TEXT("\"{FieldPath}\""));
		Params.OutputNamespaces.Add(TEXT("UObjectDisplayNames"));
	}

	if (LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::ToolTips)
	{
		Params.InputKeys.Add(TEXT("ToolTip"));
		Params.InputKeys.Add(TEXT("ShortTooltip"));
		Params.OutputKeys.Add(TEXT("\"{FieldPath}\""));
		Params.OutputKeys.Add(TEXT("\"{FieldPath}\""));
		// As UAT's generator writes them, to mimic UAT for now rather than do better. The engine looks short tooltips up
		// as "UObjectShortTooltips" (FField::GetToolTipText), so this one goes unread in both paths alike.
		Params.OutputNamespaces.Add(TEXT("UObjectToolTips"));
		Params.OutputNamespaces.Add(TEXT("UObjectShortToolTips"));
	}

	Params.bShouldGatherFromEditorOnlyData = true;

	return Params;
}

FImportPortableObjectFilesParams FImportPortableObjectFilesParams::MakeDefault()
{
	FImportPortableObjectFilesParams Params;
	Params.LocalizedTextCollapseMode = TEXT("ELocalizedTextCollapseMode::IdenticalTextIdAndSource");
	Params.POFormat = TEXT("EPortableObjectFormat::Unreal");
	return Params;
}

FExportPortableObjectFilesParams FExportPortableObjectFilesParams::MakeDefault()
{
	FExportPortableObjectFilesParams Params;
	Params.LocalizedTextCollapseMode = TEXT("ELocalizedTextCollapseMode::IdenticalTextIdAndSource");
	Params.POFormat = TEXT("EPortableObjectFormat::Unreal");
	Params.bShouldPersistCommentsOnExport = true;
	Params.bShouldAddSourceLocationsAsComments = true;
	return Params;
}

FGenerateTextLocalizationReportParams FGenerateTextLocalizationReportParams::MakeDefault(const FString& TargetName)
{
	FGenerateTextLocalizationReportParams Params;
	Params.bWordCountReport = true;
	Params.WordCountReportName = TargetName + TEXT(".csv");
	Params.bConflictReport = true;
	Params.ConflictReportName = TargetName + TEXT("_Conflicts.csv");
	return Params;
}

FConfigFileSection& FLocalizationConfigFileBuilder::AddStepSection(const TCHAR* CommandletClass)
{
	FConfigFileSection& Section = ConfigFile.FindOrAddSection(FString::Printf(TEXT("GatherTextStep%d"), StepCount));
	++StepCount;

	Section.AddValue(TEXT("CommandletClass"), FString(CommandletClass));
	return Section;
}

void FLocalizationConfigFileBuilder::AddCommonSettingsSection(const FCommonSettingsParams& Params)
{
	FConfigFileSection& Section = ConfigFile.FindOrAddSection(TEXT("CommonSettings"));

	Section.AddValues(TEXT("ManifestDependencies"), Params.ManifestDependencies);
	Section.AddValue(TEXT("SourcePath"), Params.SourcePath);
	Section.AddValue(TEXT("DestinationPath"), Params.DestinationPath);
	Section.AddValue(TEXT("ManifestName"), Params.ManifestName);
	Section.AddValue(TEXT("ArchiveName"), Params.ArchiveName);
	Section.AddValue(TEXT("PortableObjectName"), Params.PortableObjectName);
	Section.AddValue(TEXT("ResourceName"), Params.ResourceName);
	Section.AddValue(TEXT("bSkipSourceCheck"), Params.bSkipSourceCheck);
	Section.AddValue(TEXT("bValidateFormatPatterns"), Params.bValidateFormatPatterns);
	Section.AddValue(TEXT("bValidateSafeWhitespace"), Params.bValidateSafeWhitespace);
	Section.AddValue(TEXT("bValidateRichTextTags"), Params.bValidateRichTextTags);
	Section.AddValue(TEXT("NativeCulture"), Params.NativeCulture);
	Section.AddValues(TEXT("CulturesToGenerate"), Params.CulturesToGenerate);
}

void FLocalizationConfigFileBuilder::AddGatherTextFromSourceSection(const FGatherTextFromSourceParams& Params)
{
	FConfigFileSection& Section = AddStepSection(TEXT("GatherTextFromSource"));

	Section.AddValues(TEXT("SearchDirectoryPaths"), Params.SearchDirectoryPaths);
	Section.AddValues(TEXT("ExcludePathFilters"), Params.ExcludePathFilters);
	Section.AddValues(TEXT("FileNameFilters"), Params.FileNameFilters);
	Section.AddValue(TEXT("ShouldGatherFromEditorOnlyData"), Params.bShouldGatherFromEditorOnlyData);
}

// Include and exclude filters rather than ordered PathFilters, as UAT's generator writes them: a gather that requires the
// ordered form has to be given a config written for it
void FLocalizationConfigFileBuilder::AddGatherTextFromAssetsSection(const FGatherTextFromAssetsParams& Params)
{
	FConfigFileSection& Section = AddStepSection(TEXT("GatherTextFromAssets"));

	Section.AddValues(TEXT("IncludePathFilters"), Params.IncludePathFilters);
	Section.AddValues(TEXT("ExcludePathFilters"), Params.ExcludePathFilters);
	Section.AddValues(TEXT("PackageFileNameFilters"), Params.PackageFileNameFilters);
	Section.AddValues(TEXT("CollectionFilters"), Params.CollectionFilters);
	Section.AddValues(TEXT("WorldCollectionFilters"), Params.WorldCollectionFilters);
	Section.AddValues(TEXT("IncludeClasses"), Params.IncludeClasses);
	Section.AddValues(TEXT("ExcludeClasses"), Params.ExcludeClasses);
	Section.AddValue(TEXT("ShouldIncludeDerivedClasses"), Params.bShouldIncludeDerivedClasses);
	Section.AddValue(TEXT("ShouldExcludeDerivedClasses"), Params.bShouldExcludeDerivedClasses);
	Section.AddValue(TEXT("ShouldGatherFromEditorOnlyData"), Params.bShouldGatherFromEditorOnlyData);
	Section.AddValue(TEXT("SkipGatherCache"), Params.bSkipGatherCache);
}

void FLocalizationConfigFileBuilder::AddGatherTextFromMetaDataSection(const FGatherTextFromMetaDataParams& Params)
{
	FConfigFileSection& Section = AddStepSection(TEXT("GatherTextFromMetaData"));

	Section.AddValues(TEXT("ModulesToPreload"), Params.ModulesToPreload);
	Section.AddValues(TEXT("IncludePathFilters"), Params.IncludePathFilters);
	Section.AddValues(TEXT("ExcludePathFilters"), Params.ExcludePathFilters);
	Section.AddValues(TEXT("FieldTypesToInclude"), Params.FieldTypesToInclude);
	Section.AddValues(TEXT("FieldOwnerTypesToInclude"), Params.FieldOwnerTypesToInclude);
	Section.AddValues(TEXT("InputKeys"), Params.InputKeys);
	Section.AddValues(TEXT("OutputKeys"), Params.OutputKeys);
	Section.AddValues(TEXT("InputNamespaces"), Params.InputNamespaces);
	Section.AddValues(TEXT("OutputNamespaces"), Params.OutputNamespaces);
	Section.AddValue(TEXT("ShouldGatherFromEditorOnlyData"), Params.bShouldGatherFromEditorOnlyData);
}

void FLocalizationConfigFileBuilder::AddGenerateGatherManifestSection()
{
	AddStepSection(TEXT("GenerateGatherManifest"));
}

void FLocalizationConfigFileBuilder::AddGenerateGatherArchiveSection()
{
	AddStepSection(TEXT("GenerateGatherArchive"));
}

void FLocalizationConfigFileBuilder::AddImportPortableObjectFilesSection(const FImportPortableObjectFilesParams& Params)
{
	FConfigFileSection& Section = AddStepSection(TEXT("InternationalizationExport"));

	Section.AddValue(TEXT("bImportLoc"), true);
	Section.AddValue(TEXT("LocalizedTextCollapseMode"), Params.LocalizedTextCollapseMode);
	Section.AddValue(TEXT("POFormat"), Params.POFormat);
}

void FLocalizationConfigFileBuilder::AddExportPortableObjectFilesSection(const FExportPortableObjectFilesParams& Params)
{
	FConfigFileSection& Section = AddStepSection(TEXT("InternationalizationExport"));

	Section.AddValue(TEXT("bExportLoc"), true);
	Section.AddValue(TEXT("LocalizedTextCollapseMode"), Params.LocalizedTextCollapseMode);
	Section.AddValue(TEXT("POFormat"), Params.POFormat);
	Section.AddValue(TEXT("ShouldPersistCommentsOnExport"), Params.bShouldPersistCommentsOnExport);
	Section.AddValue(TEXT("ShouldAddSourceLocationsAsComments"), Params.bShouldAddSourceLocationsAsComments);
}

void FLocalizationConfigFileBuilder::AddGenerateTextLocalizationResourceSection()
{
	AddStepSection(TEXT("GenerateTextLocalizationResource"));
}

void FLocalizationConfigFileBuilder::AddGenerateTextLocalizationReportSection(const FGenerateTextLocalizationReportParams& Params)
{
	FConfigFileSection& Section = AddStepSection(TEXT("GenerateTextLocalizationReport"));

	Section.AddValue(TEXT("bWordCountReport"), Params.bWordCountReport);
	Section.AddValue(TEXT("WordCountReportName"), Params.WordCountReportName);

	if (Params.bConflictReport)
	{
		Section.AddValue(TEXT("bConflictReport"), Params.bConflictReport);
		Section.AddValue(TEXT("ConflictReportName"), Params.ConflictReportName);
	}
}

namespace Private
{
	static FLocalizationConfigFile GenerateGatherConfigFile(const FConfigFileGeneratorParams& Params)
	{
		FLocalizationConfigFileBuilder Builder(MakeStepConfigFileName(Params.TargetName, ModularConfigSuffixes::Gather));
		Builder.AddCommonSettingsSection(FCommonSettingsParams::MakeDefault(Params.TargetName, Params.TargetRootDirectory));

		// A target that exists to translate editor display names or tooltips takes its text from reflection
		// metadata, and has no source or assets of its own worth walking.
		if (Params.LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::ToolTips
			|| Params.LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::PropertyNames)
		{
			Builder.AddGatherTextFromMetaDataSection(FGatherTextFromMetaDataParams::MakeDefault(Params.TargetRootDirectory, Params.LoadingPolicy));
		}
		else
		{
			Builder.AddGatherTextFromSourceSection(FGatherTextFromSourceParams::MakeDefault(Params.TargetRootDirectory));
			Builder.AddGatherTextFromAssetsSection(FGatherTextFromAssetsParams::MakeDefault(Params.TargetRootDirectory));
		}

		Builder.AddGenerateGatherManifestSection();
		Builder.AddGenerateGatherArchiveSection();
		Builder.AddGenerateTextLocalizationReportSection(FGenerateTextLocalizationReportParams::MakeDefault(Params.TargetName));

		return Builder.Get();
	}

	static FLocalizationConfigFile GenerateExportConfigFile(const FConfigFileGeneratorParams& Params)
	{
		FLocalizationConfigFileBuilder Builder(MakeStepConfigFileName(Params.TargetName, ModularConfigSuffixes::Export));
		Builder.AddCommonSettingsSection(FCommonSettingsParams::MakeDefault(Params.TargetName, Params.TargetRootDirectory));
		Builder.AddExportPortableObjectFilesSection(FExportPortableObjectFilesParams::MakeDefault());
		return Builder.Get();
	}

	static FLocalizationConfigFile GenerateImportConfigFile(const FConfigFileGeneratorParams& Params)
	{
		FLocalizationConfigFileBuilder Builder(MakeStepConfigFileName(Params.TargetName, ModularConfigSuffixes::Import));
		Builder.AddCommonSettingsSection(FCommonSettingsParams::MakeDefault(Params.TargetName, Params.TargetRootDirectory));
		Builder.AddImportPortableObjectFilesSection(FImportPortableObjectFilesParams::MakeDefault());
		return Builder.Get();
	}

	static FLocalizationConfigFile GenerateCompileConfigFile(const FConfigFileGeneratorParams& Params)
	{
		FLocalizationConfigFileBuilder Builder(MakeStepConfigFileName(Params.TargetName, ModularConfigSuffixes::Compile));
		Builder.AddCommonSettingsSection(FCommonSettingsParams::MakeDefault(Params.TargetName, Params.TargetRootDirectory));
		Builder.AddGenerateTextLocalizationResourceSection();
		return Builder.Get();
	}

	static FLocalizationConfigFile GenerateReportsConfigFile(const FConfigFileGeneratorParams& Params)
	{
		FLocalizationConfigFileBuilder Builder(MakeStepConfigFileName(Params.TargetName, ModularConfigSuffixes::GenerateReports));
		Builder.AddCommonSettingsSection(FCommonSettingsParams::MakeDefault(Params.TargetName, Params.TargetRootDirectory));

		// The conflict report belongs to the gather, which is the only step that can produce a conflict.
		FGenerateTextLocalizationReportParams ReportParams = FGenerateTextLocalizationReportParams::MakeDefault(Params.TargetName);
		ReportParams.bConflictReport = false;
		ReportParams.ConflictReportName.Reset();

		Builder.AddGenerateTextLocalizationReportSection(ReportParams);
		return Builder.Get();
	}
}

TArray<FLocalizationConfigFile> GenerateDefaultSettingsConfigFiles(const FConfigFileGeneratorParams& Params)
{
	return {
		Private::GenerateGatherConfigFile(Params),
		Private::GenerateExportConfigFile(Params),
		Private::GenerateImportConfigFile(Params),
		Private::GenerateCompileConfigFile(Params),
		Private::GenerateReportsConfigFile(Params),
	};
}

TArray<FLocalizationConfigFile> GenerateConfigFilesFromTemplate(const FConfigFileGeneratorParams& Params, const TArray<FLocalizationConfigFile>& TemplateFiles)
{
	const TMap<FString, FString> Replacements = {
		{ TEXT("%LOCTARGETNAME%"), Params.TargetName },
		{ TEXT("%LOCTARGETROOT%"), Params.TargetRootDirectory },
	};

	TArray<FLocalizationConfigFile> GeneratedFiles;
	GeneratedFiles.Reserve(TemplateFiles.Num());

	for (const FLocalizationConfigFile& TemplateFile : TemplateFiles)
	{
		if (TemplateFile.IsEmpty())
		{
			UE_LOGF(LogLocalizationConfigGenerator, Error, "Provided template localization config file '%ls' is invalid. The file will not be used to generate a localization config file for '%ls'.", *TemplateFile.GetName(), *Params.TargetName);
			continue;
		}

		FLocalizationConfigFile GeneratedFile = TemplateFile.ReplacePlaceholders(Replacements);
		GeneratedFile.SetName(Params.TargetName + GetModularConfigSuffix(TemplateFile.GetName()) + LocalizationFileExtensions::ConfigFile);

		GeneratedFiles.Add(MoveTemp(GeneratedFile));
	}

	if (GeneratedFiles.Num() != TemplateFiles.Num())
	{
		UE_LOGF(LogLocalizationConfigGenerator, Error, "%d template files provided but %d files generated for localization target '%ls'. Verify that all provided template localization config files are valid.", TemplateFiles.Num(), GeneratedFiles.Num(), *Params.TargetName);
	}

	return GeneratedFiles;
}

}
