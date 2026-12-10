// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h" // WITH_LOW_LEVEL_TESTS, ENABLE_STATNAMEDEVENTS_UOBJECT and STATS must be defined before the #if

#if WITH_LOW_LEVEL_TESTS && ENABLE_STATNAMEDEVENTS_UOBJECT && !STATS

#include "../ObjectPtrTestClass.h"
#include "TestHarness.h"

#include "Containers/UnrealString.h"
#include "Misc/ScopeExit.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"

namespace UE::CoreUObject::Private::UObjectStatIDTest
{

static bool StatNameContains(TStatId StatID, const TCHAR* Text)
{
	return StatID.IsValidStat() && FString(StatID.GetName()).Contains(Text);
}

TEST_CASE("CoreUObject::UObjectStatID::RenamedAndDestroyedObjectStrings", "[CoreUObject][UObjectStatID]")
{
	// Strings of objects freed before this test are deleted by the second garbage collection after their free
	for (int32 Attempt = 0; Attempt < 3 && GUObjectArray.GetNumStatIDStringsPendingDelete() > 0; ++Attempt)
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	REQUIRE(GUObjectArray.GetNumStatIDStringsPendingDelete() == 0);

	const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(TEXT("/Temp/UObjectStatIDTest")));
	UPackage* Package = NewObject<UPackage>(nullptr, PackageName, RF_Transient);
	Package->AddToRoot();
	UObjectPtrTestClass* Object = NewObject<UObjectPtrTestClass>(Package, TEXT("OldStatName"));
	Object->AddToRoot();
	ON_SCOPE_EXIT
	{
		if (Object)
		{
			Object->RemoveFromRoot();
			Object->MarkAsGarbage();
		}
		Package->RemoveFromRoot();
		Package->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	};

	const TStatId OldStatID = Object->GetStatID(true);
	REQUIRE(StatNameContains(OldStatID, TEXT("OldStatName")));
	CHECK(Object->GetStatID(true) == OldStatID);

	const int32 NumRenamedObjects = GUObjectArray.GetNumRenamedObjectsWithStatIDStrings();

	SECTION("Rename keeps the old string and creates a string with the new name")
	{
		REQUIRE(Object->Rename(TEXT("NewStatName"), nullptr, REN_DontCreateRedirectors));
		CHECK(GUObjectArray.GetNumRenamedObjectsWithStatIDStrings() == NumRenamedObjects + 1);
		CHECK(StatNameContains(OldStatID, TEXT("OldStatName")));

		const TStatId NewStatID = Object->GetStatID(true);
		CHECK(StatNameContains(NewStatID, TEXT("NewStatName")));
		CHECK(!(NewStatID == OldStatID));

		REQUIRE(Object->Rename(TEXT("NewerStatName"), nullptr, REN_DontCreateRedirectors));
		CHECK(GUObjectArray.GetNumRenamedObjectsWithStatIDStrings() == NumRenamedObjects + 1);
		CHECK(StatNameContains(OldStatID, TEXT("OldStatName")));
		CHECK(StatNameContains(NewStatID, TEXT("NewStatName")));
		CHECK(StatNameContains(Object->GetStatID(true), TEXT("NewerStatName")));

		SECTION("Destroying the object deletes all of its strings two garbage collections later")
		{
			Object->RemoveFromRoot();
			Object->MarkAsGarbage();
			Object = nullptr;

			// The current string and the chain of old strings
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			CHECK(GUObjectArray.GetNumRenamedObjectsWithStatIDStrings() == NumRenamedObjects);
			CHECK(GUObjectArray.GetNumStatIDStringsPendingDelete() == 2);

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			CHECK(GUObjectArray.GetNumStatIDStringsPendingDelete() == 2);

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			CHECK(GUObjectArray.GetNumStatIDStringsPendingDelete() == 0);
		}
	}

	SECTION("Destroying an object deletes its string two garbage collections later")
	{
		Object->RemoveFromRoot();
		Object->MarkAsGarbage();
		Object = nullptr;

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		CHECK(GUObjectArray.GetNumRenamedObjectsWithStatIDStrings() == NumRenamedObjects);
		CHECK(GUObjectArray.GetNumStatIDStringsPendingDelete() == 1);
		CHECK(StatNameContains(OldStatID, TEXT("OldStatName")));

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		CHECK(GUObjectArray.GetNumStatIDStringsPendingDelete() == 0);
	}
}

} // namespace UE::CoreUObject::Private::UObjectStatIDTest

#endif
