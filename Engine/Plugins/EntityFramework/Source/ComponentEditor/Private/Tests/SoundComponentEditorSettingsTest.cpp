// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Sound/SoundComponentEditorSettings.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace SoundComponentEditorSettingsTest
{
	// Python exports EditAnywhere properties of a PythonType class or struct as editor properties (get/set_editor_property).
	void ExpectEditorProperty(FAutomationTestBase& Test, const UStruct& Owner, FName PropertyName)
	{
		const FProperty* Property = FindFProperty<FProperty>(&Owner, PropertyName);
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s found"), *PropertyName.ToString()), Property))
		{
			return;
		}
		Test.TestTrue(*FString::Printf(TEXT("%s is editable"), *PropertyName.ToString()), Property->HasAnyPropertyFlags(CPF_Edit));
		Test.TestFalse(*FString::Printf(TEXT("%s isn't hidden from script"), *PropertyName.ToString()), Property->HasMetaData(TEXT("ScriptNoExport")));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoundComponentEditorSettingsTest,
	"Audio.Editor.SoundComponentEditorSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSoundComponentEditorSettingsTest::RunTest(const FString& Parameters)
{
	using namespace SoundComponentEditorSettingsTest;

	const UClass* SettingsClass = USoundComponentEditorSettings::StaticClass();
	const UScriptStruct* FolderStruct = FPresetBaseFolder::StaticStruct();
	TestTrue(TEXT("Settings class is a Python type"), SettingsClass->HasMetaData(TEXT("PythonType")));
	TestTrue(TEXT("Preset base folder is a Python type"), FolderStruct->HasMetaData(TEXT("PythonType")));

	ExpectEditorProperty(*this, *SettingsClass, GET_MEMBER_NAME_CHECKED(USoundComponentEditorSettings, PresetBaseFolders));
	ExpectEditorProperty(*this, *SettingsClass, GET_MEMBER_NAME_CHECKED(USoundComponentEditorSettings, PresetAssetNamePrefix));
	ExpectEditorProperty(*this, *FolderStruct, GET_MEMBER_NAME_CHECKED(FPresetBaseFolder, Path));
	ExpectEditorProperty(*this, *FolderStruct, GET_MEMBER_NAME_CHECKED(FPresetBaseFolder, Label));

	// Write and read back through reflection, on a transient copy so the project's settings stay untouched.
	USoundComponentEditorSettings* Settings = NewObject<USoundComponentEditorSettings>(GetTransientPackage());

	const FStrProperty* PrefixProperty = FindFProperty<FStrProperty>(SettingsClass, GET_MEMBER_NAME_CHECKED(USoundComponentEditorSettings, PresetAssetNamePrefix));
	const FArrayProperty* FoldersProperty = FindFProperty<FArrayProperty>(SettingsClass, GET_MEMBER_NAME_CHECKED(USoundComponentEditorSettings, PresetBaseFolders));
	if (!TestNotNull(TEXT("Prefix property"), PrefixProperty) || !TestNotNull(TEXT("Folders property"), FoldersProperty))
	{
		return false;
	}

	PrefixProperty->SetPropertyValue_InContainer(Settings, TEXT("MSS_Test_"));
	TestEqual(TEXT("Prefix reads back"), Settings->PresetAssetNamePrefix, FString(TEXT("MSS_Test_")));

	FPresetBaseFolder Folder;
	Folder.Path.Path = TEXT("/Game/Audio/PresetBases");
	Folder.Label = TEXT("Project");
	TArray<FPresetBaseFolder> NewFolders = { Folder };
	FoldersProperty->CopyCompleteValue(FoldersProperty->ContainerPtrToValuePtr<void>(Settings), &NewFolders);

	if (TestEqual(TEXT("Folder count"), Settings->PresetBaseFolders.Num(), 1))
	{
		TestEqual(TEXT("Folder path reads back"), Settings->PresetBaseFolders[0].Path.Path, Folder.Path.Path);
		TestEqual(TEXT("Folder label reads back"), Settings->PresetBaseFolders[0].Label, Folder.Label);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
