// Copyright Epic Games, Inc. All Rights Reserved.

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
	}
	TestTrue(FString::Printf(TEXT("The options struct has options (%d)"), NumOptions), NumOptions > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
