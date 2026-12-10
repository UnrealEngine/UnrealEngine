// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for the invalidation (fast update) widget list (FastUpdate/).

#if WITH_SLATE_DEBUGGING && UE_SLATE_WITH_INVALIDATIONWIDGETLIST_DEBUGGING
/** A widget list with the maximum accepted PreferedElementsNum must support inserting an array node in the middle of the list. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreInvalidationWidgetListMaxElementsTest, "Slate.Core.FastUpdate.InvalidationWidgetList.MaxPreferedElementsNum", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreInvalidationWidgetListMaxElementsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	// Root - A (1 child) - 1100 leaves. With 1023 elements per array, the first array is full and has a successor.
	TSharedRef<SVerticalBox> Root = SNew(SVerticalBox);
	TSharedRef<SVerticalBox> WidgetA = SNew(SVerticalBox);
	Root->AddSlot()[WidgetA];
	WidgetA->AddSlot()[SNew(STestFixedSizeLeafWidget)];
	for (int32 Index = 0; Index < 1100; ++Index)
	{
		Root->AddSlot()[SNew(STestFixedSizeLeafWidget)];
	}

	FSlateInvalidationWidgetList::FArguments Args;
	Args.PreferedElementsNum = FSlateInvalidationWidgetList::FArguments::MaxPreferedElementsNum;
	Args.NumberElementsLeftBeforeSplitting = 40;
	Args.SortOrderPaddingBetweenArray = 2000;

	FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
	List.BuildWidgetList(Root);
	TestTrue(TEXT("The widget list integrity after the build"), List.VerifyWidgetsIndex());

	// Add children to A, which lives in the full first array: the new widgets need a new array node inserted after it.
	for (int32 Index = 0; Index < 5; ++Index)
	{
		WidgetA->AddSlot()[SNew(STestFixedSizeLeafWidget)];
	}

	struct FCallback : FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback
	{
	};
	FCallback Callback;
	const bool bIsProxyValid = List.ProcessChildOrderInvalidation(WidgetA->GetProxyHandle().GetWidgetIndex(), Callback);
	TestTrue(TEXT("The proxy of A is still valid"), bIsProxyValid);
	TestTrue(TEXT("The widget list integrity after the child order invalidation"), List.VerifyWidgetsIndex());
	TestTrue(TEXT("The widget list sort order after the child order invalidation"), List.VerifySortOrder());
	TestEqual(TEXT("A has all its children in the list"), List.FindChildren(WidgetA.Get()).Num(), 6);

	return true;
}
#endif // WITH_SLATE_DEBUGGING && UE_SLATE_WITH_INVALIDATIONWIDGETLIST_DEBUGGING

#endif // WITH_AUTOMATION_WORKER
