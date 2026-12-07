// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DNA3Asset.h"
#include "DNA3PerPlatformEnumCustomization.h"
#include "RL5Settings.h"

#include "CoreMinimal.h"
#include "ISinglePropertyView.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/PerPlatformProperties.h"
#include "UObject/UnrealType.h"

namespace UE::DNA3Editor::PerPlatformEnumTests
{
	// The value of Default a default-constructed Struct, derived from FPerPlatformInt, holds.
	int32 DefaultOf(const UScriptStruct& Struct)
	{
		TArray<uint8> Memory;
		Memory.SetNumZeroed(Struct.GetStructureSize());
		Struct.InitializeStruct(Memory.GetData());
		const int32 Default = reinterpret_cast<const FPerPlatformInt*>(Memory.GetData())->Default;
		Struct.DestroyStruct(Memory.GetData());
		return Default;
	}

	// The per-platform structs of Class's properties other than FPerPlatformInt itself, which holds a number.
	TArray<const UScriptStruct*> PerPlatformStructsOf(const UClass& Class)
	{
		TArray<const UScriptStruct*> Structs;
		for (TFieldIterator<FStructProperty> Property(&Class); Property; ++Property)
		{
			const UScriptStruct* Struct = Property->Struct;
			if (Struct != FPerPlatformInt::StaticStruct() && Struct->IsChildOf(FPerPlatformInt::StaticStruct()))
			{
				Structs.AddUnique(Struct);
			}
		}
		return Structs;
	}
}

// Every per-platform property of the plugin's settings and of a DNA3 asset whose struct names an enum is edited as that
// enum's dropdown: its struct is in the table the editor module registers the dropdown for, and its default is an
// enumerator the dropdown shows. A new such property with no dropdown fails here.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDNA3EditorEveryPerPlatformEnumIsADropdown,
	"RigLogic5.DNA3.Editor.EveryPerPlatformSettingHoldingAnEnumIsEditedAsThatEnumsDropdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDNA3EditorEveryPerPlatformEnumIsADropdown::RunTest(const FString& Parameters)
{
	using namespace UE::DNA3Editor::PerPlatformEnumTests;

	const TArray<FDNA3PerPlatformEnum> Table = UE::DNA3Editor::PerPlatformEnums();
	TArray<const UScriptStruct*> Declared = PerPlatformStructsOf(*URL5Settings::StaticClass());
	Declared.Append(PerPlatformStructsOf(*UDNA3Asset::StaticClass()));
	TestEqual(TEXT("the five per-platform enum settings are declared"), Declared.Num(), 5);
	for (const UScriptStruct* Struct : Declared)
	{
		TestTrue(*FString::Printf(TEXT("%s has its dropdown"), *Struct->GetName()),
			Table.ContainsByPredicate([Struct](const FDNA3PerPlatformEnum& Entry) { return Entry.Struct == Struct; }));
	}
	TestEqual(TEXT("the table holds the declared structs alone"), Table.Num(), Declared.Num());
	for (const FDNA3PerPlatformEnum& Entry : Table)
	{
		const int32 Default = DefaultOf(*Entry.Struct);
		if (!TestNotNull(*FString::Printf(TEXT("%s: the enum of its dropdown"), *Entry.Struct->GetName()), Entry.Enum))
		{
			continue;
		}
		const int32 Index = Entry.Enum->GetIndexByValue(Default);
		TestTrue(*FString::Printf(TEXT("%s: its default %d is an enumerator the dropdown shows"), *Entry.Struct->GetName(), Default),
			Index != INDEX_NONE && !Entry.Enum->HasMetaData(TEXT("Hidden"), Index));
	}
	return true;
}

// Through the handle a property view gives a DNA3 asset's CookedContent, the dropdown's reads and writes: a platform's
// override is added holding the default's value, each enumerator chosen for it is stored as its value unchanged and read
// back, the default keeps its own, and the override is removed again. A details view gives the property no row of its
// own: the dropdown's header is empty, so its per-platform rows stand in the property's place, none holding a handle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDNA3EditorAPerPlatformDropdownStoresTheEnumeratorsValue,
	"RigLogic5.DNA3.Editor.APerPlatformDropdownStoresEachEnumeratorsValueUnchangedAndReadsItBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDNA3EditorAPerPlatformDropdownStoresTheEnumeratorsValue::RunTest(const FString& Parameters)
{
	UDNA3Asset* Asset = NewObject<UDNA3Asset>(GetTransientPackage(), NAME_None, RF_Transient);
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedPtr<ISinglePropertyView> View = PropertyModule.CreateSingleProperty(Asset, GET_MEMBER_NAME_CHECKED(UDNA3Asset, CookedContent), FSinglePropertyParams());
	const TSharedPtr<IPropertyHandle> Handle = View.IsValid() ? View->GetPropertyHandle() : nullptr;
	if (!TestTrue(TEXT("a property view gives CookedContent its handle"), Handle.IsValid() && Handle->IsValidHandle()))
	{
		Asset->MarkAsGarbage();
		return false;
	}
	const TSharedRef<IPropertyHandle> StructHandle = Handle.ToSharedRef();
	const FName Platform(TEXT("RL5DropdownTestPlatform"));
	TestTrue(TEXT("an override is added for the platform"), UE::DNA3Editor::AddPlatformOverride(StructHandle, Platform));
	const int32* Added = Asset->CookedContent.PerPlatform.Find(Platform);
	TestTrue(TEXT("holding the default's value"), Added != nullptr && *Added == Asset->CookedContent.Default);
	const UEnum* Enum = StaticEnum<EDNA3CookedContent>();
	for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
	{
		const int32 Chosen = static_cast<int32>(Enum->GetValueByIndex(Index));
		const TSharedPtr<IPropertyHandle> Value = UE::DNA3Editor::FindPerPlatformValue(StructHandle, Platform);
		int32 ReadBack = INDEX_NONE;
		const bool bWritten = Value.IsValid() && Value->SetValue(Chosen) == FPropertyAccess::Success && Value->GetValue(ReadBack) == FPropertyAccess::Success;
		const int32* Stored = Asset->CookedContent.PerPlatform.Find(Platform);
		TestTrue(*FString::Printf(TEXT("%s: stored as its value %d and read back"), *Enum->GetNameStringByIndex(Index), Chosen),
			bWritten && ReadBack == Chosen && Stored != nullptr && *Stored == Chosen);
	}
	int32 Default = INDEX_NONE;
	const TSharedPtr<IPropertyHandle> DefaultValue = UE::DNA3Editor::FindPerPlatformValue(StructHandle, NAME_None);
	TestTrue(TEXT("the default keeps its own value"), DefaultValue.IsValid() && DefaultValue->GetValue(Default) == FPropertyAccess::Success
		&& Default == static_cast<int32>(EDNA3CookedContent::Runtime) && Asset->CookedContent.Default == Default);
	TestTrue(TEXT("the override is removed"), UE::DNA3Editor::RemovePlatformOverride(StructHandle, Platform) && !Asset->CookedContent.PerPlatform.Contains(Platform));
	TestFalse(TEXT("a platform with no override has no value to edit"), UE::DNA3Editor::FindPerPlatformValue(StructHandle, Platform).IsValid());
	Asset->MarkAsGarbage();
	return true;
}

#endif
