// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/WindowTitleBarAreaSlot.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// The slot setters store their values when the slot is not in a title bar area.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindowTitleBarAreaSlotSettersWithoutParentTest,
		"System.Engine.UMG.Components.WindowTitleBarAreaSlot.SettersWithoutParent",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWindowTitleBarAreaSlotSettersWithoutParentTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWindowTitleBarAreaSlot> Slot(NewObject<UWindowTitleBarAreaSlot>(GetTransientPackage()));
	Slot->SetPadding(FMargin(3.0f));
	Slot->SetHorizontalAlignment(HAlign_Center);
	Slot->SetVerticalAlignment(VAlign_Bottom);

	TestEqual(TEXT("Padding is stored"), Slot->GetPadding(), FMargin(3.0f));
	TestEqual(TEXT("Horizontal alignment is stored"), Slot->GetHorizontalAlignment(), HAlign_Center);
	TestEqual(TEXT("Vertical alignment is stored"), Slot->GetVerticalAlignment(), VAlign_Bottom);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
