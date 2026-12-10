// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseEditorSettings.h"
#include "Settings/EditorLoadingSavingSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseEditorSettings)

#define LOCTEXT_NAMESPACE "VerseEditorSettings"


UVerseEditorSettings::UVerseEditorSettings()
{
	SectionName = FName("VerseEditor");
}

FName UVerseEditorSettings::GetContainerName() const
{
	return FName("Editor");
}

FName UVerseEditorSettings::GetCategoryName() const
{ 
	return FName("ContentEditors");
}

FText UVerseEditorSettings::GetSectionText() const
{
	return LOCTEXT("SectionText", "Verse");
}

FText UVerseEditorSettings::GetSectionDescription() const
{
	return LOCTEXT("SectionDescription", "Customize Verse Editing.");
}

void UVerseEditorSettings::SetUseInsidersVSCodeIfAvailable(bool bUse)
{
	GetMutableDefault<UVerseEditorSettings>()->bUseInsidersVSCodeIfAvailable = bUse;
}

bool UVerseEditorSettings::UseInsidersVSCodeIfAvailable()
{
	return GetDefault<UVerseEditorSettings>()->bUseInsidersVSCodeIfAvailable;
}

bool UVerseEditorSettings::ShouldCompileVerseOnAssetEditorSave()
{
	return GetDefault<UVerseEditorSettings>()->bCompileVerseOnAssetEditorSave;
}

FName UVerseEditorSettings::GetPreferredVerseEditor()
{
	return GetDefault<UVerseEditorSettings>()->PreferredVerseEditor;
}

void UVerseEditorSettings::SetPreferredVerseEditor(FName EditorId)
{
	UVerseEditorSettings* Settings = GetMutableDefault<UVerseEditorSettings>();
	Settings->PreferredVerseEditor = EditorId;
	Settings->PostEditChange();
	Settings->SaveConfig();
}

FName UVerseEditorSettings::GetPreferredVerseEditorPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UVerseEditorSettings, PreferredVerseEditor);
}

#undef LOCTEXT_NAMESPACE