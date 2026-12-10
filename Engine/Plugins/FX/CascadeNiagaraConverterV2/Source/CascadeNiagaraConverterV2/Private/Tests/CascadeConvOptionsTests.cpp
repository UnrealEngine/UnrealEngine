// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeConvOptions.h"

#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvOptionsCategorizedTest, "CascadeConvV2.Invariants.OptionsCategorized",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvOptionsCategorizedTest::RunTest(const FString& Parameters)
{
	// The convert dialog groups options by category in a details view.
	int32 NumOptions = 0;
	for (TFieldIterator<FProperty> It(FCascadeConvOptions::StaticStruct()); It; ++It)
	{
		++NumOptions;
		TestTrue(FString::Printf(TEXT("%s is editable"), *It->GetName()), It->HasAnyPropertyFlags(CPF_Edit));
		TestFalse(FString::Printf(TEXT("%s has a category"), *It->GetName()), It->GetMetaData(TEXT("Category")).IsEmpty());
		TestFalse(FString::Printf(TEXT("%s has a display name"), *It->GetName()), It->GetMetaData(TEXT("DisplayName")).IsEmpty());
		TestFalse(FString::Printf(TEXT("%s has a tooltip"), *It->GetName()), It->GetToolTipText().IsEmpty());

		// Small enums show as segmented buttons with short labels; each choice's tooltip carries the detail.
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(*It))
		{
			const UEnum* Enum = EnumProperty->GetEnum();
			const int32 NumValues = Enum->ContainsExistingMax() ? Enum->NumEnums() - 1 : Enum->NumEnums();
			if (NumValues >= 2 && NumValues <= 4)
			{
				TestTrue(FString::Printf(TEXT("%s uses SegmentedDisplay"), *It->GetName()), It->HasMetaData(TEXT("SegmentedDisplay")));
			}
			for (int32 Index = 0; Index < NumValues; ++Index)
			{
				const FString Label = Enum->GetDisplayNameTextByIndex(Index).ToString();
				TestTrue(FString::Printf(TEXT("%s choice '%s' has a short label"), *It->GetName(), *Label), Label.Len() <= 20);
				TestFalse(FString::Printf(TEXT("%s choice '%s' has a tooltip"), *It->GetName(), *Label), Enum->GetToolTipTextByIndex(Index).IsEmpty());
			}
		}
	}
	TestTrue(FString::Printf(TEXT("The options struct has options (%d)"), NumOptions), NumOptions > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
