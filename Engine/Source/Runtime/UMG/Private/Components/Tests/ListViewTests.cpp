// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ListView.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::ListViewTests
{
	/** Gives the tests access to the protected OnListItemOuterEndPlayed of UListView. */
	struct FListViewAccess : public UListView
	{
		static void CallOnListItemOuterEndPlayed(UListView& ListView, AActor* ItemOuter, EEndPlayReason::Type EndPlayReason)
		{
			(ListView.*(&FListViewAccess::OnListItemOuterEndPlayed))(ItemOuter, EndPlayReason);
		}
	};
}

// When the outer actor of listed items ends play, every item it owns is removed, including an item listed twice.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FListViewItemOuterEndPlayedWithDuplicateItemsTest,
		"System.Engine.UMG.Components.ListView.ItemOuterEndPlayedWithDuplicateItems",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FListViewItemOuterEndPlayedWithDuplicateItemsTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UTEST_NOT_NULL(TEXT("Test world created"), World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};

	AActor* ItemOuter = World->SpawnActor<AActor>();
	UTEST_NOT_NULL(TEXT("Item outer spawned"), ItemOuter);

	// Any UObject can be a list item. Give the data tables a row struct: a table without one logs an error when it is
	// emptied on destruction outside the transient package, which happens when the test world is collected.
	UDataTable* OwnedItem = NewObject<UDataTable>(ItemOuter);
	OwnedItem->RowStruct = FTableRowBase::StaticStruct();
	TStrongObjectPtr<UDataTable> OtherItem(NewObject<UDataTable>(GetTransientPackage()));
	OtherItem->RowStruct = FTableRowBase::StaticStruct();

	TStrongObjectPtr<UListView> ListView(NewObject<UListView>(GetTransientPackage()));
	ListView->AddItems({ OtherItem.Get(), OwnedItem, OwnedItem });
	UTEST_EQUAL(TEXT("Duplicate items are accepted by AddItems"), ListView->GetNumItems(), 3);

	UE::UMG::Private::ListViewTests::FListViewAccess::CallOnListItemOuterEndPlayed(*ListView, ItemOuter, EEndPlayReason::Destroyed);

	TestEqual(TEXT("Every item owned by the actor is removed"), ListView->GetNumItems(), 1);
	TestTrue(TEXT("The unrelated item is kept"), ListView->GetListItems().Contains(OtherItem.Get()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
