// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GatherTextFromVerseCommandlet.h"

#include "GatherTextPathMatcher.h"
#include "Internationalization/InternationalizationMetadata.h"
#include "ISolarisEditorModule.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"
#include "uLang/VerseLocalizationGen.h"
#include "ULangUEUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GatherTextFromVerseCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextFromVerseCommandlet, Log, All);
namespace GatherTextFromVerseCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

bool UGatherTextFromVerseCommandlet::ShouldRunInDryRun(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const
{
	const FString* GatherType = ParamVals.Find(UGatherTextCommandletBase::GatherTypeParam);
	// If the param is not specified, it is assumed that both source and assets are to be gathered 
	return !GatherType || *GatherType == TEXT("Verse") || *GatherType == TEXT("All");
}

int32 UGatherTextFromVerseCommandlet::Main(const FString& Params)
{
	// Parse command line - we're interested in the param vals
	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);
	
	// GatherTextConfigPath
	const FString GatherTextConfigPath = ParamVals.FindRef(TEXT("Config"));
	if (GatherTextConfigPath.IsEmpty())
	{
		UE_LOGFMT(LogGatherTextFromVerseCommandlet, Error, "No config specified.",
			("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// SectionName
	const FString SectionName = ParamVals.FindRef(TEXT("Section"));
	if (SectionName.IsEmpty())
	{
		UE_LOGFMT(LogGatherTextFromVerseCommandlet, Error, "No config section specified.",
			("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// GatheredSourceBasePath
	FString GatheredSourceBasePath;
	GetPathFromConfig(*SectionName, TEXT("GatheredSourceBasePath"), GatheredSourceBasePath, GatherTextConfigPath);
	if (GatheredSourceBasePath.IsEmpty())
	{
		GatheredSourceBasePath = UGatherTextCommandletBase::GetProjectBasePath();
	}

	const bool bUseOrderedPathMatcher = ShouldUseOrderedPathMatcher();
	UE_LOGFMT(LogGatherTextFromVerseCommandlet, Display, "Filtering gathered paths in section {section} with {matcher}.",
		("section", *SectionName),
		("matcher", bUseOrderedPathMatcher ? TEXT("FOrderedPathMatcher") : TEXT("FFuzzyPathMatcher")),
		("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
	);

	TArray<FString> IncludePathFilters;
	TArray<FString> ExcludePathFilters;
	TArray<FOrderedPathMatcher::FPathFilter> PathFilters;

	// PathFilters
	const bool bArePathFiltersValid = GetPathFiltersFromConfig(*SectionName, TEXT("PathFilters"), PathFilters, GatherTextConfigPath);

	// IncludePathFilters
	GetPathArrayFromConfig(*SectionName, TEXT("IncludePathFilters"), IncludePathFilters, GatherTextConfigPath);

	if (bUseOrderedPathMatcher)
	{
		if (!bArePathFiltersValid || PathFilters.IsEmpty())
		{
			UE_LOGFMT(LogGatherTextFromVerseCommandlet, Error, "No valid path filters in section {section}.",
				("section", *SectionName),
				("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}
	else if (IncludePathFilters.Num() == 0)
	{
		UE_LOGFMT(LogGatherTextFromVerseCommandlet, Error, "No include path filters in section {section}.",
			("section", *SectionName),
			("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// ExcludePathFilters
	GetPathArrayFromConfig(*SectionName, TEXT("ExcludePathFilters"), ExcludePathFilters, GatherTextConfigPath);

	// CompileVerse
	bool bCompileVerse = true;
	GetBoolFromConfig(*SectionName, TEXT("CompileVerse"), bCompileVerse, GatherTextConfigPath);

	// VerseProjects
	TArray<FString> VerseProjects;
	{
		GetPathArrayFromConfig(*SectionName, TEXT("VerseProjects"), VerseProjects, GatherTextConfigPath);
		
		bool bIncludeCurrentVerseProject = true;
		GetBoolFromConfig(*SectionName, TEXT("bIncludeCurrentVerseProject"), bIncludeCurrentVerseProject, GatherTextConfigPath);
		if (bIncludeCurrentVerseProject)
		{
			FString CurrentVerseProject = FPaths::GetBaseFilename(FULangConversionUtils::ULangStrToFString(ISolarisEditorModule::Get().GetProjectFilePath()));
			if (!CurrentVerseProject.IsEmpty())
			{
				VerseProjects.Insert(MoveTemp(CurrentVerseProject), 0);
			}
		}
	}

	// Do we have anything to gather from?
	if (VerseProjects.IsEmpty())
	{
		UE_LOGFMT(LogGatherTextFromVerseCommandlet, Warning, "No Verse projects were specified to gather localization from. Skipping Verse gather...",
			("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
		);
		return 0;
	}

	// Build Verse prior to gathering
	if (bCompileVerse && !ISolarisEditorModule::Get().BuildScripts())
	{
		UE_LOGFMT(LogGatherTextFromVerseCommandlet, Error, "Failed to build Verse scripts prior to gathering localization. Check for Verse compile errors.",
			("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// Build the final set of path filters
	{
		FGatherTextContext Context;
		Context.CommandletClass = GetClass()->GetClassPathName();
		Context.PreferredPathType = FGatherTextContext::EPreferredPathType::Root;

		if (bUseOrderedPathMatcher)
		{
			AppendAdditionalGatherPathFilters(Context, PathFilters);
		}
		else
		{
			FGatherTextDelegates::GetAdditionalGatherPathsForContext.Broadcast(GatherManifestHelper->GetTargetName(), Context, IncludePathFilters, ExcludePathFilters);
		}
	}
	const FFuzzyPathMatcher FuzzyPathMatcher = FFuzzyPathMatcher(IncludePathFilters, ExcludePathFilters);
	const FOrderedPathMatcher OrderedPathMatcher = FOrderedPathMatcher(MoveTemp(PathFilters));
	const auto IsPathIncluded = [bUseOrderedPathMatcher, &FuzzyPathMatcher, &OrderedPathMatcher](const FString& InPath)
	{
		return bUseOrderedPathMatcher
			? OrderedPathMatcher.TestPath(InPath) == FOrderedPathMatcher::EPathMatch::Included
			: FuzzyPathMatcher.TestPath(InPath) == FFuzzyPathMatcher::EPathMatch::Included;
	};

	// Filter the localization info of each Verse project
	struct FFilteredLocalizationInfo
	{
		FString Path;
		FString Default;
		FString Where;
	};
	TArray<FFilteredLocalizationInfo> FilteredLocalizationInfos;
	for (const FString& VerseProject : VerseProjects)
	{
		auto LocalizationInfos = ISolarisEditorModule::Get().GetLocalizationInfo(FULangConversionUtils::FStringToULangStr(VerseProject));
		if (!LocalizationInfos)
		{
			UE_LOGFMT(LogGatherTextFromVerseCommandlet, Display, "No Verse localization data exists for project '{projectName}'. This project will be skipped.",
				("projectName", *VerseProject),
				("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
			);
			continue;
		}
		for (const uLang::FSolLocalizationInfo& LocalizationInfo : *LocalizationInfos)
		{
			FString Path(FULangConversionUtils::ULangStrToFString(LocalizationInfo.Path));
			FString Default(FULangConversionUtils::ULangStrToFString(LocalizationInfo.Default));
			FString Where(FULangConversionUtils::ULangStrToFString(LocalizationInfo.Where));

			// Note: The localization pie requires a key and doesn't gather empty default values
			if (!Path.IsEmpty() && FText::ShouldGatherForLocalization(Default) && IsPathIncluded(Where))
			{
				FilteredLocalizationInfos.Add({ MoveTemp(Path), MoveTemp(Default), MoveTemp(Where) });
			}
		}
	}

	// For an incremental gather, only the info from the Verse files that changed since the gather revision is gathered again
	if (IsGatheringIncrementally())
	{
		// Where is the file followed by the range of the text (eg, File.verse(12,5,12,30)), so the changes are checked on its file
		auto GetWhereFile = [](const FString& InWhere) -> FString
		{
			int32 RangeStart = INDEX_NONE;
			if (InWhere.EndsWith(TEXT(")")) && InWhere.FindLastChar(TEXT('('), RangeStart))
			{
				return InWhere.Left(RangeStart);
			}
			return InWhere;
		};

		TSet<FString> FilteredFiles;
		for (const FFilteredLocalizationInfo& FilteredLocalizationInfo : FilteredLocalizationInfos)
		{
			FilteredFiles.Add(GetWhereFile(FilteredLocalizationInfo.Where));
		}

		TArray<FString> ChangedFiles = FilteredFiles.Array();
		KeepIncrementalGatherChangedFiles(ChangedFiles);
		const TSet<FString> ChangedFileSet(MoveTemp(ChangedFiles));

		FilteredLocalizationInfos.RemoveAll([&ChangedFileSet, &GetWhereFile](const FFilteredLocalizationInfo& FilteredLocalizationInfo)
		{
			return !ChangedFileSet.Contains(GetWhereFile(FilteredLocalizationInfo.Where));
		});
	}

	for (FFilteredLocalizationInfo& FilteredLocalizationInfo : FilteredLocalizationInfos)
	{
		FManifestContext SourceContext;
		SourceContext.Key = MoveTemp(FilteredLocalizationInfo.Path);
		SourceContext.SourceLocation = MoveTemp(FilteredLocalizationInfo.Where);
		FPaths::MakePathRelativeTo(SourceContext.SourceLocation, *GatheredSourceBasePath);
		AddGatheredSourceText(FLocKey(), FLocItem(MoveTemp(FilteredLocalizationInfo.Default)), SourceContext, &SourceContext.SourceLocation);
	}

	return 0;
}
