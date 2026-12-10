// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_EDITORONLY_DATA
// FixupOrphanedWidgetNames renames a named slot widget that has the same name as a widget of the tree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWidgetTreeFixupDuplicateWidgetNamesTest,
		"System.Engine.UMG.WidgetTree.FixupDuplicateWidgetNames",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWidgetTreeFixupDuplicateWidgetNamesTest::RunTest(const FString& Parameters)
{
	AddExpectedMessage(TEXT("Contain duplicate FName"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("Renaming '"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	TStrongObjectPtr<UWidgetTree> WidgetTree(NewObject<UWidgetTree>(GetTransientPackage()));
	UCanvasPanel* RootPanel = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootPanel"));
	WidgetTree->RootWidget = RootPanel;

	UTextBlock* TreeText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("DuplicateText"));
	RootPanel->AddChild(TreeText);

	// Named slot content with the same FName but a different outer, which is how the duplicate shows up in content.
	TStrongObjectPtr<UObject> OtherOuter(NewObject<UWidgetTree>(GetTransientPackage()));
	UTextBlock* SlotText = NewObject<UTextBlock>(OtherOuter.Get(), TreeText->GetFName());
	WidgetTree->NamedSlotBindings.Add(TEXT("SomeSlot"), SlotText);
	UTEST_EQUAL(TEXT("Both widgets start with the same name"), TreeText->GetFName(), SlotText->GetFName());

	WidgetTree->FixupOrphanedWidgetNames();

	TestNotEqual(TEXT("The duplicate name is repaired"), TreeText->GetFName(), SlotText->GetFName());
	TestEqual(TEXT("The tree widget is still in the tree"), RootPanel->GetChildAt(0), static_cast<UWidget*>(TreeText));
	return true;
}

// The renamed widget's new name must skip DuplicateText_0 to _63, which named slot widgets of another outer already use.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWidgetTreeFixupRenameAvoidsOtherOuterNamesTest,
		"System.Engine.UMG.WidgetTree.FixupRenameAvoidsNamesOfOtherOuters",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWidgetTreeFixupRenameAvoidsOtherOuterNamesTest::RunTest(const FString& Parameters)
{
	AddExpectedMessage(TEXT("Contain duplicate FName"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("Renaming '"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	TStrongObjectPtr<UWidgetTree> WidgetTree(NewObject<UWidgetTree>(GetTransientPackage()));
	UCanvasPanel* RootPanel = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootPanel"));
	WidgetTree->RootWidget = RootPanel;

	const FName DuplicateName(TEXT("DuplicateText"));
	UTextBlock* TreeText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), DuplicateName);
	RootPanel->AddChild(TreeText);

	// Named slots are visited after the tree hierarchy, in insertion order: these are in the name map before the duplicate is found.
	TStrongObjectPtr<UObject> OtherOuter(NewObject<UWidgetTree>(GetTransientPackage()));
	constexpr int32 NumOtherOuterNames = 64;
	for (int32 Index = 0; Index < NumOtherOuterNames; ++Index)
	{
		const FName SuffixedName(DuplicateName, NAME_EXTERNAL_TO_INTERNAL(Index));
		WidgetTree->NamedSlotBindings.Add(FName(*FString::Printf(TEXT("OtherSlot_%d"), Index)),
			NewObject<UTextBlock>(OtherOuter.Get(), SuffixedName));
	}

	UTextBlock* SlotText = NewObject<UTextBlock>(OtherOuter.Get(), DuplicateName);
	WidgetTree->NamedSlotBindings.Add(TEXT("DuplicateSlot"), SlotText);

	WidgetTree->FixupOrphanedWidgetNames();

	TSet<FName> UsedNames;
	int32 NumWidgets = 0;
	WidgetTree->ForEachWidget([&UsedNames, &NumWidgets](UWidget* Widget)
	{
		UsedNames.Add(Widget->GetFName());
		++NumWidgets;
	});
	TestEqual(FString::Printf(TEXT("Every widget of the tree has its own name (renamed widget: %s)"), *TreeText->GetName()),
		UsedNames.Num(), NumWidgets);
	TestEqual(TEXT("The tree widget is still in the tree"), RootPanel->GetChildAt(0), static_cast<UWidget*>(TreeText));
	return true;
}
#endif // WITH_EDITORONLY_DATA

#endif // WITH_DEV_AUTOMATION_TESTS
