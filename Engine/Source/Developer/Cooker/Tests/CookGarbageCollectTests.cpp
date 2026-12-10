// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Cooker/CookGarbageCollect.h"
#include "CookTestAsset.h"
#include "Misc/ScopeExit.h"
#include "TestHarness.h"
#include "UObject/Package.h"

namespace UE::Cook::Tests
{

TEST_CASE("Cooker::GarbageCollect::The soft GC list holds every public object of a package and no other", "[Cooker]")
{
	UPackage* Package = CreatePackage(TEXT("/CookerTests/SoftGC"));
	UCookTestAsset* Public = NewObject<UCookTestAsset>(Package, TEXT("Public"), RF_Public);
	UCookTestAsset* Private = NewObject<UCookTestAsset>(Package, TEXT("Private"));
	UCookTestAsset* Transient = NewObject<UCookTestAsset>(GetTransientPackage(), NAME_None, RF_Public);

	TArray<UObject*> Buffer;
	ON_SCOPE_EXIT
	{
		UPackage::SoftGCPackageToObjectList.Empty(); // it holds views into Buffer
		for (UObject* Object : { (UObject*)Public, (UObject*)Private, (UObject*)Transient, (UObject*)Package })
		{
			Object->MarkAsGarbage();
		}
	};
	ConstructSoftGCPackageToObjectList(Buffer);

	int32 NumListed = 0;
	for (const TPair<UPackage*, TArrayView<TObjectPtr<UObject>>>& Pair : UPackage::SoftGCPackageToObjectList)
	{
		NumListed += Pair.Value.Num();
		CHECK(Pair.Key != GetTransientPackage());
	}
	CHECK(NumListed == Buffer.Num());
	TArrayView<TObjectPtr<UObject>>* Objects = UPackage::SoftGCPackageToObjectList.Find(Package);
	REQUIRE(Objects);
	CHECK(Objects->Contains(Public));
	CHECK(!Objects->Contains(Private));
	CHECK(!Buffer.Contains(Transient));
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
