// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ExpandableArea.h"
#include "Misc/AutomationTest.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UMGComponentTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

// SetBorderBrush gives Slate a pointer to the widget's own brush, not to the caller's argument.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FExpandableAreaSetBorderBrushKeepsOwnCopyTest,
		"System.Engine.UMG.Components.ExpandableArea.SetBorderBrushKeepsOwnCopy",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FExpandableAreaSetBorderBrushKeepsOwnCopyTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UExpandableArea> ExpandableArea(NewObject<UExpandableArea>(GetTransientPackage()));
	const TSharedRef<SWidget> SlateWidget = ExpandableArea->TakeWidget();

	FSlateBrush CallerBrush;
	CallerBrush.TintColor = FSlateColor(FLinearColor(0.1f, 0.2f, 0.3f, 1.0f));
	ExpandableArea->SetBorderBrush(CallerBrush);

	const TArray<const FSlateBrush*> BorderImages = UE::UMG::Private::ComponentTestHelpers::CollectBorderImages(SlateWidget);
	TestFalse(TEXT("No Slate border points at the caller's (possibly temporary) brush"), BorderImages.Contains(&CallerBrush));
	TestTrue(TEXT("A Slate border points at the widget's own brush"), BorderImages.Contains(&ExpandableArea->GetBorderBrush()));

	ExpandableArea->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
