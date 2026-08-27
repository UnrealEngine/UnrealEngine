// Copyright Epic Games, Inc. All Rights Reserved.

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

bool UGatherTextFromVerseCommandlet::ShouldRunInPreview(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const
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

	// IncludePathFilters
	TArray<FString> IncludePathFilters;
	GetPathArrayFromConfig(*SectionName, TEXT("IncludePathFilters"), IncludePathFilters, GatherTextConfigPath);
	if (IncludePathFilters.Num() == 0)
	{
		UE_LOGFMT(LogGatherTextFromVerseCommandlet, Error, "No include path filters in section {section}.",
			("section", *SectionName),
			("id", GatherTextFromVerseCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	// ExcludePathFilters
	TArray<FString> ExcludePathFilters;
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

		FGatherTextDelegates::GetAdditionalGatherPathsForContext.Broadcast(GatherManifestHelper->GetTargetName(), Context, IncludePathFilters, ExcludePathFilters);
	}
	const FFuzzyPathMatcher FuzzyPathMatcher = FFuzzyPathMatcher(IncludePathFilters, ExcludePathFilters);

	// Process each Verse project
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
		// Filter the localization info
		for (const uLang::FSolLocalizationInfo& LocalizationInfo : *LocalizationInfos)
		{
			FString Path(FULangConversionUtils::ULangStrToFString(LocalizationInfo.Path));
			FString Default(FULangConversionUtils::ULangStrToFString(LocalizationInfo.Default));
			FString Where(FULangConversionUtils::ULangStrToFString(LocalizationInfo.Where));

			// Note: The localization pie requires a key and doesn't gather empty default values
			if (!Path.IsEmpty() && FText::ShouldGatherForLocalization(Default) && FuzzyPathMatcher.TestPath(Where) == FFuzzyPathMatcher::EPathMatch::Included)
			{
				FManifestContext SourceContext;
				SourceContext.Key = Path;
				SourceContext.SourceLocation = MoveTemp(Where);
				FPaths::MakePathRelativeTo(SourceContext.SourceLocation, *GatheredSourceBasePath);
				GatherManifestHelper->AddSourceText(FLocKey(), FLocItem(MoveTemp(Default)), SourceContext, &SourceContext.SourceLocation);
			}
		}
	}

	return 0;
}
