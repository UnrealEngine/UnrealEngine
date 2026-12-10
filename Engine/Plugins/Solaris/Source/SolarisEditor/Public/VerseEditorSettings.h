// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "CoreMinimal.h"
#include "VerseEditorSettings.generated.h"

#define UE_API SOLARISEDITOR_API

/** Parameters for creating a verse file */
UCLASS(MinimalAPI, config = EditorSettings)
class UVerseEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UE_API UVerseEditorSettings();

	//~ UDeveloperSettings interface
	UE_API virtual FName GetContainerName() const override;
	UE_API virtual FName GetCategoryName() const override;
	UE_API virtual FText GetSectionText() const override;
	UE_API virtual FText GetSectionDescription() const override;

	static UE_API void SetUseInsidersVSCodeIfAvailable(bool bValue);
	static UE_API bool UseInsidersVSCodeIfAvailable();

	static UE_API bool ShouldCompileVerseOnAssetEditorSave();

	/** The selected Verse editor's IVerseEditorAccessor::GetFName(); None means Default. */
	static UE_API FName GetPreferredVerseEditor();
	/** Set and save the Verse editor preference. Prefer ISolarisEditorModule::SetPreferredVerseEditor, which validates the name. */
	static UE_API void SetPreferredVerseEditor(FName EditorId);
	static UE_API FName GetPreferredVerseEditorPropertyName();

private:
	UPROPERTY(config, EditAnywhere, Category = Code, meta = (DisplayName = "Use Insiders Version of VSCode (if available)"))
	bool bUseInsidersVSCodeIfAvailable = false;

	/** Which editor opens .verse files. Default = the Custom Command Line (Verse Scripting settings) if one is set, otherwise Visual Studio Code. */
	UPROPERTY(config, EditAnywhere, Category = Code, meta = (DisplayName = "Verse Editor"))
	FName PreferredVerseEditor;

	/** While enabled, the manual Compile Verse button is hidden from the asset editors. */
	UPROPERTY(config, EditAnywhere, Category = Code, meta = (DisplayName = "Compile Verse on Asset Editor Save", ConfigRestartRequired = true))
	bool bCompileVerseOnAssetEditorSave = false;
};

#undef UE_API
