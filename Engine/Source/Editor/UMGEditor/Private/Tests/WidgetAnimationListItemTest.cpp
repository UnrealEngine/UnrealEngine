// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/WidgetAnimation.h"
#include "Misc/AutomationTest.h"
#include "TabFactory/WidgetAnimationListItem.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// A newly created (or duplicated) animation is only referenced by its list item until the user commits its name.
// It survives a garbage collection while the rename box is open, and is released with the list item.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetAnimationListItemPendingNewAnimationSurvivesGCTest,
	"Editor.UMG.Animation.WidgetAnimationListItem.PendingNewAnimationSurvivesGC",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetAnimationListItemPendingNewAnimationSurvivesGCTest::RunTest(const FString& Parameters)
{
	UWidgetAnimation* NewAnimation = NewObject<UWidgetAnimation>(GetTransientPackage(), NAME_None, RF_Transient);
	TWeakObjectPtr<UWidgetAnimation> WeakAnimation(NewAnimation);

	TSharedPtr<FWidgetAnimationListItem> Item = MakeShared<FWidgetAnimationListItem>(NewAnimation, /*bInRenameRequestPending*/ true, /*bInNewAnimation*/ true);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("A new animation pending its rename survives garbage collection"), WeakAnimation.IsValid());
	TestTrue(TEXT("The list item still points at the live animation"), WeakAnimation.Get() == Item->Animation);

	Item.Reset();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The animation is released once the list item goes away"), WeakAnimation.IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
