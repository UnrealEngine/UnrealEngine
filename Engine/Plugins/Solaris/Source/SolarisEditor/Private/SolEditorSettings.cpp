// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SolEditorSettings.h"
#include "AssetRegistry/AssetData.h"
#include "Internationalization/Regex.h"
#include "Misc/Paths.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMPackageName.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SolEditorSettings)

DEFINE_LOG_CATEGORY_STATIC(SolEditorSanitizationSettings, Log, All)

bool USolEditorSettings::IsVerseClassAlias(UClass* Class)
{
	if (ensure(Class))
	{
		for (const FVerseClassAlias& VerseAlias : USolEditorSettings::GetVerseClassAliases())
		{
			UClass* ResolvedClass = VerseAlias.VerseClassPath.LoadSynchronous();
			if (ensureMsgf(ResolvedClass, TEXT("Failed to load class from Verse class path `%s`"), *VerseAlias.VerseClassPath.ToString())
				&& Class->IsChildOf(ResolvedClass))
			{
				return true;
			}
		}
	}
	return false;
}

bool USolEditorSettings::IsVerseClassAlias(const FAssetData& AssetData)
{
	FString ParentClassName;
	AssetData.GetTagValue(UVerseClass::NativeParentClassTagName, ParentClassName);
	if (!ParentClassName.IsEmpty() && ParentClassName != TEXT("None"))
	{
		UClass* ParentClass = UClass::TryFindTypeSlow<UClass>(FPackageName::ExportTextPathToObjectPath(ParentClassName));
		return IsVerseClassAlias(ParentClass);
	}
	return false;
}

USolEditorUserSettings::USolEditorUserSettings() :
	bPromptForRetryOnFailedBuild((uint32)true)
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("Verse");
}

bool USolEditorUserSettings::GetPromptForRetryOnFailedBuild()
{
	return GetDefault<USolEditorUserSettings>()->bPromptForRetryOnFailedBuild;
}

void USolEditorUserSettings::SetPromptForRetryOnFailedBuild(bool bPrompt)
{
	USolEditorUserSettings* Settings = GetMutableDefault<USolEditorUserSettings>();
	if (bPrompt != Settings->bPromptForRetryOnFailedBuild)
	{
		Settings->bPromptForRetryOnFailedBuild = bPrompt;
		Settings->PostEditChange();
		Settings->SaveConfig();
	}
}

bool USolEditorUserSettings::GetIgnorePendingLinkTasksOnPIE()
{
	return GetDefault<USolEditorUserSettings>()->bIgnorePendingLinkTasksOnPIE;
}

void USolEditorUserSettings::SetIgnorePendingLinkTasksOnPIE(bool bIgnore)
{
	USolEditorUserSettings* Settings = GetMutableDefault<USolEditorUserSettings>();
	if (bIgnore != Settings->bIgnorePendingLinkTasksOnPIE)
	{
		Settings->bIgnorePendingLinkTasksOnPIE = bIgnore;
		Settings->PostEditChange();
		Settings->SaveConfig();
	}
}

TArray<FString> USolEditorUserSettings::GetScriptTemplateDirectories()
{
	TArray<FString> Directories;

	const USolEditorUserSettings* Settings = GetDefault<USolEditorUserSettings>();
	Directories.Reserve(Settings->NativeScriptTemplateDirectories.Num() + Settings->ScriptTemplateDirectories.Num());

	Directories = Settings->NativeScriptTemplateDirectories;

	for (const FDirectoryPath& DirectoryPath : Settings->ScriptTemplateDirectories)
	{
		FString NormalizedPath = FPaths::ConvertRelativePathToFull(DirectoryPath.Path);
		FPaths::RemoveDuplicateSlashes(NormalizedPath);
		FPaths::NormalizeDirectoryName(NormalizedPath);
		Directories.AddUnique(MoveTemp(NormalizedPath));
	}

	return Directories;
}

void USolEditorUserSettings::AddNativeScriptTemplateDirectory(const FString& Dir)
{
	USolEditorUserSettings* Settings = GetMutableDefault<USolEditorUserSettings>();
	FString NormalizedPath = FPaths::ConvertRelativePathToFull(Dir);
	FPaths::RemoveDuplicateSlashes(NormalizedPath);
	FPaths::NormalizeDirectoryName(NormalizedPath);
	Settings->NativeScriptTemplateDirectories.AddUnique(NormalizedPath);
}

bool USolEditorUserSettings::GetEnableContentBrowserIntegration()
{
	return GetDefault<USolEditorUserSettings>()->bEnableContentBrowserIntegration;
}

bool USolEditorUserSettings::GetHideEmptyDirsInVerseExplorer()
{
	return GetDefault<USolEditorUserSettings>()->bHideEmptyDirsInVerseExplorer;
}

void USolEditorUserSettings::SetHideEmptyDirsInVerseExplorer(bool bHide)
{
	USolEditorUserSettings* Settings = GetMutableDefault<USolEditorUserSettings>();
	if (bHide != Settings->bHideEmptyDirsInVerseExplorer)
	{
		Settings->bHideEmptyDirsInVerseExplorer = bHide;
		Settings->PostEditChange();
		Settings->SaveConfig();
	}
}

const TArray<FString>& USolEditorUserSettings::GetVerseExplorerExpandedPaths()
{
	return GetDefault<USolEditorUserSettings>()->VerseExplorerExpandedPaths;
}

void USolEditorUserSettings::SetVerseExplorerExpandedPaths(const TArray<FString>& InPaths)
{
	USolEditorUserSettings* Settings = GetMutableDefault<USolEditorUserSettings>();
	Settings->VerseExplorerExpandedPaths = InPaths;
	Settings->bVerseExplorerHasSavedExpansionState = true;
	Settings->PostEditChange();
	Settings->SaveConfig();
}

bool USolEditorUserSettings::GetVerseExplorerHasSavedExpansionState()
{
	return GetDefault<USolEditorUserSettings>()->bVerseExplorerHasSavedExpansionState;
}

void USolEditorUserSettings::ResetVerseExplorerExpansionState()
{
	USolEditorUserSettings* Settings = GetMutableDefault<USolEditorUserSettings>();
	Settings->VerseExplorerExpandedPaths.Empty();
	Settings->bVerseExplorerHasSavedExpansionState = false;
	Settings->PostEditChange();
	Settings->SaveConfig();
}

bool USolEditorUserSettings::HasCustomScriptEditorCommandLine()
{
	return !GetDefault<USolEditorUserSettings>()->CustomScriptEditorCommandLine.TrimStartAndEnd().IsEmpty();
}

bool USolEditorUserSettings::BuildCustomScriptEditorCommandLine(const FString& InFilePath, const int32 InLine, const int32 InCharacter, bool& bIsURL, FString& Command, FString& Args)
{
	FString CustomCommandLine = GetDefault<USolEditorUserSettings>()->CustomScriptEditorCommandLine;

	if (!CustomCommandLine.IsEmpty())
	{
		bIsURL = CustomCommandLine.Contains(TEXT("://"));
		CustomCommandLine.ConvertTabsToSpacesInline(4);
		CustomCommandLine.TrimStartAndEndInline();
		CustomCommandLine.ReplaceInline(TEXT("%Line%"), *FString::FromInt(InLine));
		CustomCommandLine.ReplaceInline(TEXT("%Column%"), *FString::FromInt(InCharacter));

		if (bIsURL)
		{
			CustomCommandLine.ReplaceInline(TEXT("%File%"), *InFilePath, ESearchCase::IgnoreCase);
			Command = CustomCommandLine;
			return true;
		}
		else
		{
			FString PlatformFilePath = InFilePath;
			FPaths::MakePlatformFilename(PlatformFilePath);
			CustomCommandLine.ReplaceInline(TEXT("%File%"), *PlatformFilePath, ESearchCase::IgnoreCase);
			if (CustomCommandLine.StartsWith(TEXT("\"")))
			{
				int32 CommandEnd = CustomCommandLine.Find(TEXT("\""), ESearchCase::IgnoreCase, ESearchDir::FromStart, 1);
				if (CommandEnd > 1)
				{
					Command = CustomCommandLine.RightChop(1).Left(CommandEnd - 1);
					Args = CustomCommandLine.RightChop(CommandEnd + 1);
					return true;
				}
			}
			else if (CustomCommandLine.Split(TEXT(" "), &Command, &Args) && FPaths::FileExists(Command))
			{
				return true;
			}
		}
	}

	return false;
}

bool USolEditorSanitizationSettings::GetHideInvalidHyperlinks()
{
	return GetDefault<USolEditorSanitizationSettings>()->bHideInvalidHyperlinks;
}

bool USolEditorSanitizationSettings::IsPathValid(const FString& InFilePath)
{
	const USolEditorSanitizationSettings* DefaultSettings = GetDefault<USolEditorSanitizationSettings>();
	const TArray<FString>& AnyPatternRequiredList = DefaultSettings->AnyPatternRequiredList;
	if (AnyPatternRequiredList.Num() == 0)
	{
		return true;
	}

	for (const FString& P : AnyPatternRequiredList)
	{
		const FRegexPattern RegexPattern(P, ERegexPatternFlags::CaseInsensitive);
		FRegexMatcher RegexMatcher(RegexPattern, InFilePath);
		if (RegexMatcher.FindNext())
		{
			return true;
		}
	}

#if !UE_BUILD_SHIPPING
	UE_LOGF(SolEditorSanitizationSettings, Log, "Invalid path: '%ls'", *InFilePath);
#endif

	if (DefaultSettings->bDisablePathValidation)
	{
		return true;
	}
	else
	{
		return false;
	}
}

FString USolEditorSanitizationSettings::ConvertToLocalPath(const FString& InServerPath, const FString& InLocalPath, const FString& InDefaultPathPattern)
{
	FString ConvertedPath;
	const USolEditorSanitizationSettings* DefaultSettings = GetDefault<USolEditorSanitizationSettings>();
	FString PathPattern = DefaultSettings->ReplaceServerPathPattern;
	if (PathPattern.IsEmpty())
	{
		PathPattern = InDefaultPathPattern;
	}
	const FRegexPattern RegexPattern(PathPattern, ERegexPatternFlags::CaseInsensitive);

	FString ServerDir;
	FRegexMatcher CLMatcher(RegexPattern, InServerPath);
	if (CLMatcher.FindNext())
	{
		ServerDir = CLMatcher.GetCaptureGroup(1);
	}
	ConvertedPath = InServerPath.Replace(*ServerDir, *InLocalPath);
	FPaths::NormalizeFilename(ConvertedPath);
	return ConvertedPath;
}
