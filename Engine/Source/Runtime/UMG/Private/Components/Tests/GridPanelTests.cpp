// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/GridPanel.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// SetColumnFill and SetRowFill reject a negative index with a warning, and grow the fill arrays for a valid index.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGridPanelNegativeFillIndexTest,
		"System.Engine.UMG.Components.GridPanel.NegativeFillIndex",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGridPanelNegativeFillIndexTest::RunTest(const FString& Parameters)
{
	AddExpectedMessage(TEXT("Invalid column index -1"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("Invalid row index -1"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	TStrongObjectPtr<UGridPanel> GridPanel(NewObject<UGridPanel>(GetTransientPackage()));
	GridPanel->SetColumnFill(-1, 1.0f);
	GridPanel->SetRowFill(-1, 1.0f);

	GridPanel->SetColumnFill(1, 0.5f);
	GridPanel->SetRowFill(0, 0.25f);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UTEST_EQUAL(TEXT("Column fill grows to the requested index"), GridPanel->ColumnFill.Num(), 2);
	UTEST_EQUAL(TEXT("Row fill grows to the requested index"), GridPanel->RowFill.Num(), 1);
	TestEqual(TEXT("Column fill value"), GridPanel->ColumnFill[1], 0.5f);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
