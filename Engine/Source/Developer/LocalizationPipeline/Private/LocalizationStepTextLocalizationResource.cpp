// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationStepTextLocalizationResource.h"

#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/TextKey.h"
#include "Internationalization/TextLocalizationResource.h"
#include "LocalizationFileUtil.h"
#include "LocalizationSourceControlUtil.h"
#include "LocInfoFile.h"
#include "LocTextHelper.h"
#include "Logging/LogMacros.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "TextLocalizationResourceGenerator.h"
#include "UObject/NameTypes.h"

// Category unchanged from when this ran inside the commandlet, so existing log parsing keeps working.
DEFINE_LOG_CATEGORY_STATIC(LogGenerateTextLocalizationResourceCommandlet, Log, All);

namespace UE::Localization::Pipeline
{

bool FTextLocalizationResourceStep::Run(const FStepContext& Context)
{
	UE_SCOPED_TIMER(TEXT("UGenerateTextLocalizationResourceCommandlet::Main"), LogGenerateTextLocalizationResourceCommandlet, Display);

	const FConfigReader& Config = Context.Config;

	// Get source path.
	FString SourcePath;
	if (!Config.GetPath(TEXT("SourcePath"), SourcePath))
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No source path specified.");
		return false;
	}

	// Get manifest name.
	FString ManifestName;
	if (!Config.GetString(TEXT("ManifestName"), ManifestName))
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No manifest name specified.");
		return false;
	}

	// Get archive name.
	FString ArchiveName;
	if (!Config.GetString(TEXT("ArchiveName"), ArchiveName))
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No archive name specified.");
		return false;
	}

	// Get cultures to generate.
	FString NativeCultureName;
	if (!Config.GetString(TEXT("NativeCulture"), NativeCultureName))
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No native culture specified.");
		return false;
	}

	// Get cultures to generate.
	TArray<FString> CulturesToGenerate;
	Config.GetStringArray(TEXT("CulturesToGenerate"), CulturesToGenerate);

	if (CulturesToGenerate.Num() == 0)
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No cultures specified for generation.");
		return false;
	}

	for (const FString& CultureToGenerate : CulturesToGenerate)
	{
		if (!FInternationalization::Get().GetCulture(CultureToGenerate))
		{
			UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Verbose, "Specified culture is not a valid runtime culture, but may be a valid base language: %ls", *CultureToGenerate);
		}
	}

	// Get destination path.
	FString DestinationPath;
	if (!Config.GetPath(TEXT("DestinationPath"), DestinationPath))
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No destination path specified.");
		return false;
	}

	// Get resource name.
	FString ResourceName;
	if (!Config.GetString(TEXT("ResourceName"), ResourceName))
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No resource name specified.");
		return false;
	}

	EGenerateLocResFlags GenerateFlags = EGenerateLocResFlags::None;

	// Get whether to skip the source check.
	{
		bool bSkipSourceCheck = false;
		Config.GetBool(TEXT("bSkipSourceCheck"), bSkipSourceCheck);
		GenerateFlags |= (bSkipSourceCheck ? EGenerateLocResFlags::AllowStaleTranslations : EGenerateLocResFlags::None);
	}

	// Get whether to validate format patterns.
	{
		bool bValidateFormatPatterns = false;
		Config.GetBool(TEXT("bValidateFormatPatterns"), bValidateFormatPatterns);
		GenerateFlags |= (bValidateFormatPatterns ? EGenerateLocResFlags::ValidateFormatPatterns : EGenerateLocResFlags::None);
	}

	// Get whether to validate whitespace.
	{
		bool bValidateSafeWhitespace = false;
		Config.GetBool(TEXT("bValidateSafeWhitespace"), bValidateSafeWhitespace);
		GenerateFlags |= (bValidateSafeWhitespace ? EGenerateLocResFlags::ValidateSafeWhitespace : EGenerateLocResFlags::None);
	}

	// Get whether to validate Rich Text tags.
	{
		bool bValidateRichTextTags = false;
		Config.GetBool(TEXT("bValidateRichTextTags"), bValidateRichTextTags);
		GenerateFlags |= (bValidateRichTextTags ? EGenerateLocResFlags::ValidateRichTextTags : EGenerateLocResFlags::None);
	}

	// Load the manifest and all archives
	FLocTextHelper LocTextHelper(SourcePath, ManifestName, ArchiveName, NativeCultureName, CulturesToGenerate, Context.GatherManifestHelper->GetLocFileNotifies(), Context.GatherManifestHelper->GetPlatformSplitMode());
	LocTextHelper.SetCopyrightNotice(Context.GatherManifestHelper->GetCopyrightNotice());
	{
		FText LoadError;
		if (!LocTextHelper.LoadAll(ELocTextHelperLoadFlags::Load, &LoadError))
		{
			UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Warning, "%ls", *LoadError.ToString());
			return true;
		}
	}

	const TSharedPtr<ILocFileNotifies> ResourceFileNotifies = MakeShared<FLocFileSCCNotifies>(Context.SourceControlInfo);

	// Recorded next to the manifest the resources are compiled from. A dry run records nothing, as its output is temporary,
	// and a failed compile may already have written some resources, so it still counts as a change. Run without a revision,
	// the step clears what it recorded instead, as its outputs may no longer match it.
	namespace LocInfo = UE::Localization::LocInfo;
	const FString LocInfoPath = LocInfo::GetLocInfoPath(SourcePath, ManifestName);
	auto RecordCompile = [&Context, &LocInfoPath](LocInfo::EStepRevisions InRevisions)
	{
		return Context.bIsRunningDryRun
			|| LocInfo::RecordStepRevision(LocInfoPath, LocInfo::StepNames::Compile, Context.WorkspaceRevision, InRevisions, Context.GatherManifestHelper->GetLocFileNotifies());
	};

	// Generate the LocMeta file for all cultures
	{
		const FString TextLocalizationMetaDataResourcePath = DestinationPath / FPaths::GetBaseFilename(ResourceName) + TEXT(".locmeta");

		const bool bLocMetaFileSaved = UE::Localization::FileUtil::WriteFileIfModified(TextLocalizationMetaDataResourcePath,
			[&LocTextHelper, &ResourceName](const FString& Filename)
			{
				FTextLocalizationMetaDataResource LocMeta;
				return FTextLocalizationResourceGenerator::GenerateLocMeta(LocTextHelper, ResourceName, LocMeta) && LocMeta.SaveToFile(Filename);
			}, &UE::Localization::FileUtil::BinaryHash, ResourceFileNotifies);

		if (bLocMetaFileSaved)
		{
			UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Log, "Generated file %ls", *TextLocalizationMetaDataResourcePath);
		}
		else
		{
			UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "Could not write file %ls", *TextLocalizationMetaDataResourcePath);
			RecordCompile(LocInfo::EStepRevisions::LastChanged);
			return false;
		}
	}

	TSharedPtr<ILocFileNotifies> LocFileNotifies = LocTextHelper.GetLocFileNotifies();

	if (LocFileNotifies)
	{
		LocFileNotifies->BeginParallelTasks();
	}

	// Generate the LocRes file for each culture
	std::atomic<bool> bSuccess = true;
	ParallelFor(TEXT("GenerateTextLocalizationResourceCommandlet"), CulturesToGenerate.Num(), 1,
		[&CulturesToGenerate, &DestinationPath, &ResourceName, &LocTextHelper, &ResourceFileNotifies, GenerateFlags, &bSuccess](int32 Index)
	{
		const FString& CultureName = CulturesToGenerate[Index];

		auto GenerateSingleLocRes = [&DestinationPath, &CultureName, &ResourceName, &ResourceFileNotifies](const FTextLocalizationResource& InLocRes, const FName InPlatformName) -> bool
		{
			FString TextLocalizationResourcePath;
			if (InPlatformName.IsNone())
			{
				TextLocalizationResourcePath = DestinationPath / CultureName / ResourceName;
			}
			else
			{
				TextLocalizationResourcePath = DestinationPath / FPaths::GetPlatformLocalizationFolderName() / InPlatformName.ToString() / CultureName / ResourceName;
			}

			const bool bLocResFileSaved = UE::Localization::FileUtil::WriteFileIfModified(TextLocalizationResourcePath,
				[&InLocRes](const FString& Filename)
				{
					return InLocRes.SaveToFile(Filename);
				}, &UE::Localization::FileUtil::BinaryHash, ResourceFileNotifies);

			if (bLocResFileSaved)
			{
				UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Log, "Generated file %ls", *TextLocalizationResourcePath);
			}
			else
			{
				UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "Could not write file %ls", *TextLocalizationResourcePath);
				return false;
			}

			return true;
		};

		FTextLocalizationResource PlatformAgnosticLocRes;
		TMap<FName, TSharedRef<FTextLocalizationResource>> PerPlatformLocRes;
		const FTextKey LocResId = DestinationPath / CultureName / ResourceName;
		if (!FTextLocalizationResourceGenerator::GenerateLocRes(LocTextHelper, CultureName, GenerateFlags, LocResId, PlatformAgnosticLocRes, PerPlatformLocRes))
		{
			UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "Failed to generate LocRes %ls", *LocResId.ToString());
			bSuccess = false;
			return;
		}

		if (!GenerateSingleLocRes(PlatformAgnosticLocRes, FName()))
		{
			bSuccess = false;
		}
		for (const auto& PerPlatformLocResPair : PerPlatformLocRes)
		{
			if (!GenerateSingleLocRes(*PerPlatformLocResPair.Value, PerPlatformLocResPair.Key))
			{
				bSuccess = false;
			}
		}
	});

	if (LocFileNotifies)
	{
		LocFileNotifies->EndParallelTasks();
	}

	if (!bSuccess)
	{
		RecordCompile(LocInfo::EStepRevisions::LastChanged);
		return false;
	}

	// A success that cannot be recorded fails the step, as the resources it wrote would no longer match what is recorded
	return RecordCompile(LocInfo::EStepRevisions::LastSucceeded | LocInfo::EStepRevisions::LastChanged);
}

}
