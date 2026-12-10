// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Engine/EngineTypes.h"
#include "Engine/DeveloperSettings.h"

#include "SolEditorSettings.generated.h"

#define UE_API SOLARISEDITOR_API

/** Struct used to configure which Verse assets to scan for and display them into the associated folder */
USTRUCT()
struct FVerseClassAlias
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftClassPtr<UObject> VerseClassPath;
};

UCLASS(config = Editor)
class USolEditorSettings : public UObject
{
	GENERATED_BODY()

public:
	/** 
	 * Verse class aliases are used to display interactable Verse classes in the content browser
	 * example -> creative devices which can be drag-and-dropped into levels
	 */
	static TArray<FVerseClassAlias> GetVerseClassAliases()
	{
		return GetDefault<USolEditorSettings>()->VerseClassAliases;
	}

	static UE_API bool IsVerseClassAlias(UClass* Class);
	static UE_API bool IsVerseClassAlias(const FAssetData& AssetData);

private:
	/** List of UClasses to scan and create aliases for in the content browser */
	UPROPERTY(config, EditAnywhere, Category = Scripts, meta = (DisplayName = "Verse Class Aliases"))
	TArray<FVerseClassAlias> VerseClassAliases;
};

UCLASS(MinimalAPI, config = EditorPerProjectUserSettings, meta = (DisplayName = "Verse Scripting"))
class USolEditorUserSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UE_API USolEditorUserSettings();

	static UE_API bool GetPromptForRetryOnFailedBuild();
	static UE_API void SetPromptForRetryOnFailedBuild(bool bPrompt);

	static UE_API bool GetIgnorePendingLinkTasksOnPIE();
	static UE_API void SetIgnorePendingLinkTasksOnPIE(bool bIgnore);

	static UE_API TArray<FString> GetScriptTemplateDirectories();

	/** Adds a native script template search directory (not added to persistent user config) */
	static UE_API void AddNativeScriptTemplateDirectory(const FString& Dir);

	static UE_API bool GetEnableContentBrowserIntegration();

	static UE_API bool GetHideEmptyDirsInVerseExplorer();
	static UE_API void SetHideEmptyDirsInVerseExplorer(bool bHide);

	static UE_API const TArray<FString>& GetVerseExplorerExpandedPaths();
	static UE_API void SetVerseExplorerExpandedPaths(const TArray<FString>& InPaths);
	static UE_API bool GetVerseExplorerHasSavedExpansionState();
	static UE_API void ResetVerseExplorerExpansionState();

	static UE_API bool BuildCustomScriptEditorCommandLine(const FString& InFilePath, const int32 InLine, const int32 InCharacter, bool& bIsURL, FString& Command, FString& Args);

	/** True if the user has set a Custom Script Editor Command Line. */
	static UE_API bool HasCustomScriptEditorCommandLine();

private:
	UPROPERTY(EditAnywhere, config, Category = Notifications, meta = (DisplayName = "Prompt for Rebuild on Failed Build"))
	uint32 bPromptForRetryOnFailedBuild : 1;

	UPROPERTY(EditAnywhere, config, Category = Notifications, meta = (DisplayName = "Ignore Incomplete Linking on PIE"))
	uint32 bIgnorePendingLinkTasksOnPIE : 1;

	/** Directories where Verse script templates can be found (including subfolders) */
	UPROPERTY(config, EditAnywhere, Category = Scripts, meta = (DisplayName = "Script Template Directories"))
	TArray<FDirectoryPath> ScriptTemplateDirectories;

	UPROPERTY(config, EditAnywhere, Category = Scripts, meta = (DisplayName = "Custom script edtior command line", ToolTip = "Used when Editor Preferences > Content Editors > Verse > Verse Editor is 'Custom Command Line', or 'Default' while this is set. The following parameters will be replaced at calltime: %file% %line% %column%"))
	FString CustomScriptEditorCommandLine;

	TArray<FString> NativeScriptTemplateDirectories;

	/** Should Verse scripts be available in the Content Browser? */
	UPROPERTY(config, EditAnywhere, Category=Scripts, meta=(ConfigRestartRequired=true))
	bool bEnableContentBrowserIntegration = false;

	/** Whether the Verse Explorer hides directories with no .verse file descendants */
	UPROPERTY(config)
	bool bHideEmptyDirsInVerseExplorer = false;

	/** Verse Explorer item paths that should start expanded next time the widget is constructed, ordered oldest-first */
	UPROPERTY(config)
	TArray<FString> VerseExplorerExpandedPaths;

	/** True once the Verse Explorer has saved any expansion state (distinguishes first-load from user-collapsed-everything) */
	UPROPERTY(config)
	bool bVerseExplorerHasSavedExpansionState = false;
};

UCLASS(MinimalAPI, config = Engine)
class USolEditorSanitizationSettings : public UObject
{
	GENERATED_BODY()

public:
	USolEditorSanitizationSettings(){}

	static UE_API bool GetHideInvalidHyperlinks();
	static UE_API bool IsPathValid(const FString& InFilePath);
	static UE_API FString ConvertToLocalPath(const FString& InServerPath, const FString& InLocalPath, const FString& InDefaultPathPattern);

private:

	/** 
	 * If set to true IsPathValid will always return true 
	 */
	UPROPERTY(config)
	bool bDisablePathValidation = false;

	/** 
	 * If set to true hyperlinks to paths that do not pass the valid 
	 * check will not even be displayed in editor log messages 
	 */
	UPROPERTY(config)
	bool bHideInvalidHyperlinks = false;

	/** 
	 * List of regex patterns for which at least one must be
	 * found in the path for it to be valid
	 */
	UPROPERTY(config)
	TArray<FString> AnyPatternRequiredList;

	/**
	 * Regex pattern for replacing the server path with a local one
	 */
	UPROPERTY(config)
	FString ReplaceServerPathPattern;
};

#undef UE_API
