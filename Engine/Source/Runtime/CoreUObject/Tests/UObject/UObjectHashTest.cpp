// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "../ObjectPtrTestClass.h"
#include "TestHarness.h"

#include "Containers/Set.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeExit.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectHashPrivate.h"
#include "UObject/UObjectIterator.h"

namespace UE::CoreUObject::Private::UObjectHashTest
{

/** Creates rooted test objects and destroys them when it goes out of scope */
class FTestObjects
{
public:
	~FTestObjects()
	{
		for (UObject* Object : Objects)
		{
			Object->RemoveFromRoot();
			Object->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	UPackage* NewPackage()
	{
		const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(TEXT("/Temp/UObjectHashTest")));
		return Add(NewObject<UPackage>(nullptr, PackageName, RF_Transient));
	}

	template <typename T>
	T* New(UObject* Outer, FName Name)
	{
		return Add(NewObject<T>(Outer, T::StaticClass(), Name));
	}

	/** Unroots objects and runs the garbage collector to destroy them */
	void Destroy(TConstArrayView<UObject*> ObjectsToDestroy)
	{
		for (UObject* Object : ObjectsToDestroy)
		{
			Objects.Remove(Object);
			Object->RemoveFromRoot();
			Object->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

private:
	template <typename T>
	T* Add(T* Object)
	{
		Object->AddToRoot();
		Objects.Add(Object);
		return Object;
	}

	TSet<UObject*> Objects;
};

/** Collects log output so the statistics functions can be run without writing to the log */
class FNullOutputDevice : public FOutputDevice
{
public:
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		++NumLines;
	}

	int32 NumLines = 0;
};

/** Returns the number of objects that a test can create, which is half of the object slots that are free, so the tests also fit a low object limit */
static int32 GetMaxNumTestObjects()
{
	return (GUObjectArray.GetObjectArrayCapacity() - GUObjectArray.GetObjectArrayNumMinusAvailable()) / 2;
}

static TArray<UObject*> GetObjectsWithOuterSlow(const UObject* Outer)
{
	TArray<UObject*> Result;
	for (FThreadSafeObjectIterator It; It; ++It)
	{
		if (It->GetOuter() == Outer)
		{
			Result.Add(*It);
		}
	}
	return Result;
}

TEST_CASE("UE::CoreUObject::UObjectHash::FindByNameAndOuter", "[CoreUObject][UObjectHash]")
{
	FTestObjects TestObjects;
	UPackage* PackageA = TestObjects.NewPackage();
	UPackage* PackageB = TestObjects.NewPackage();

	constexpr int32 NumObjects = 200;
	TArray<UObject*> ObjectsA;
	TArray<UObject*> ObjectsB;
	for (int32 Index = 0; Index < NumObjects; ++Index)
	{
		const FName Name(TEXT("HashTestObject"), Index + 1);
		ObjectsA.Add(TestObjects.New<UObjectPtrTestClass>(PackageA, Name));
		ObjectsB.Add(TestObjects.New<UObjectPtrTestClass>(PackageB, Name));
	}

	for (int32 Index = 0; Index < NumObjects; ++Index)
	{
		const FName Name(TEXT("HashTestObject"), Index + 1);
		CHECK(StaticFindObjectFast(UObjectPtrTestClass::StaticClass(), PackageA, Name) == ObjectsA[Index]);
		CHECK(StaticFindObjectFast(UObjectPtrTestClass::StaticClass(), PackageB, Name) == ObjectsB[Index]);
		CHECK(StaticFindObjectFast(nullptr, PackageA, Name) == ObjectsA[Index]);
		CHECK(DoesObjectPossiblyExist(PackageA, Name));

		TArray<UObject*> FoundObjects;
		CHECK(StaticFindAllObjectsFastInternal(FoundObjects, UObjectPtrTestClass::StaticClass(), Name));
		REQUIRE(FoundObjects.Num() == 2);
		// Objects with the same name are found in the order in which they were hashed
		CHECK(FoundObjects[0] == ObjectsA[Index]);
		CHECK(FoundObjects[1] == ObjectsB[Index]);
	}

	const FName MissingName(TEXT("HashTestObject"), NumObjects + 1);
	CHECK(StaticFindObjectFast(nullptr, PackageA, MissingName) == nullptr);
	CHECK(!DoesObjectPossiblyExist(PackageA, MissingName));
	CHECK(StaticFindObjectFast(UObjectPtrAbstractDerivedTestClass::StaticClass(), PackageA, FName(TEXT("HashTestObject"), 1)) == nullptr);

	CHECK(StaticFindObjectFast(UPackage::StaticClass(), nullptr, PackageA->GetFName()) == PackageA);
	CHECK(StaticFindFirstObject(UPackage::StaticClass(), *PackageB->GetName()) == PackageB);
}

TEST_CASE("UE::CoreUObject::UObjectHash::Inners", "[CoreUObject][UObjectHash]")
{
	FTestObjects TestObjects;
	UPackage* PackageA = TestObjects.NewPackage();
	UPackage* PackageB = TestObjects.NewPackage();
	UObject* Outer = TestObjects.New<UObjectPtrTestClass>(PackageA, TEXT("HashTestOuter"));

	constexpr int32 NumInners = 50;
	TArray<UObject*> Inners;
	TArray<UObject*> NestedInners;
	for (int32 Index = 0; Index < NumInners; ++Index)
	{
		UObject* Inner = TestObjects.New<UObjectPtrTestClass>(Outer, FName(TEXT("HashTestInner"), Index + 1));
		Inners.Add(Inner);
		NestedInners.Add(TestObjects.New<UObjectPtrTestClass>(Inner, TEXT("HashTestNestedA")));
		NestedInners.Add(TestObjects.New<UObjectPtrTestClass>(Inner, TEXT("HashTestNestedB")));
	}

	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::None);
		// Inners are returned in the order in which they were hashed
		CHECK(Results == Inners);
		CHECK(TSet<UObject*>(Results).Num() == TSet<UObject*>(GetObjectsWithOuterSlow(Outer)).Num());
	}

	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::IncludeNestedObjects);
		CHECK(Results.Num() == NumInners * 3);
		TSet<UObject*> Expected(Inners);
		Expected.Append(NestedInners);
		CHECK(Expected.Difference(TSet<UObject*>(Results)).Num() == 0);
	}

	{
		int32 NumVisited = 0;
		ForEachObjectWithOuter(Outer, [&NumVisited](UObject* Object) { ++NumVisited; }, EGetObjectsFlags::IncludeNestedObjects);
		CHECK(NumVisited == NumInners * 3);

		NumVisited = 0;
		ForEachObjectWithOuterBreakable(Outer, [&NumVisited](UObject* Object) { return ++NumVisited < 10; }, EGetObjectsFlags::IncludeNestedObjects);
		CHECK(NumVisited == 10);
	}

	CHECK(FindObjectWithOuter(Outer, UObjectPtrTestClass::StaticClass()) == Inners[0]);
	CHECK(FindObjectWithOuter(Outer, nullptr, FName(TEXT("HashTestInner"), 7)) == Inners[6]);
	CHECK(FindObjectWithOuter(NestedInners[0]) == nullptr);

	// Renaming to another outer moves the object and keeps its own inners
	UObject* MovedInner = Inners[3];
	const FName OldName = MovedInner->GetFName();
	REQUIRE(MovedInner->Rename(TEXT("HashTestMoved"), PackageB, REN_DontCreateRedirectors | REN_NonTransactional));
	Inners.RemoveAt(3);
	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::None);
		CHECK(Results == Inners);
	}
	CHECK(StaticFindObjectFast(nullptr, Outer, OldName) == nullptr);
	CHECK(StaticFindObjectFast(nullptr, PackageB, TEXT("HashTestMoved")) == MovedInner);
	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(MovedInner, Results, EGetObjectsFlags::None);
		CHECK(Results.Num() == 2);
	}

	// Destroying inners removes them from the inner lists of their outer
	const TArray<UObject*> DestroyedInners = { Inners[0], Inners[10], Inners.Last() };
	TArray<UObject*> ObjectsToDestroy = DestroyedInners;
	for (UObject* Inner : DestroyedInners)
	{
		GetObjectsWithOuter(Inner, ObjectsToDestroy, EGetObjectsFlags::None);
		Inners.Remove(Inner);
	}
	TestObjects.Destroy(ObjectsToDestroy);
	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::None);
		CHECK(Results == Inners);
		CHECK(TSet<UObject*>(GetObjectsWithOuterSlow(Outer)).Num() == Inners.Num());
	}
}

TEST_CASE("UE::CoreUObject::UObjectHash::ObjectsOfClass", "[CoreUObject][UObjectHash]")
{
	FTestObjects TestObjects;
	UPackage* Package = TestObjects.NewPackage();

	TArray<UObject*> ObjectsBefore;
	GetObjectsOfClass(UObjectPtrAbstractDerivedTestClass::StaticClass(), ObjectsBefore);

	constexpr int32 NumObjects = 37;
	TArray<UObject*> Objects;
	for (int32 Index = 0; Index < NumObjects; ++Index)
	{
		Objects.Add(TestObjects.New<UObjectPtrAbstractDerivedTestClass>(Package, FName(TEXT("HashTestDerived"), Index + 1)));
	}

	{
		TArray<UObject*> Results;
		GetObjectsOfClass(UObjectPtrAbstractDerivedTestClass::StaticClass(), Results);
		CHECK(Results.Num() == ObjectsBefore.Num() + NumObjects);
		CHECK(TSet<UObject*>(Objects).Difference(TSet<UObject*>(Results)).Num() == 0);

		TArray<UObject*> DerivedResults;
		GetObjectsOfClass(UObjectPtrAbstractTestClass::StaticClass(), DerivedResults, /*bIncludeDerivedClasses*/ true);
		CHECK(TSet<UObject*>(Objects).Difference(TSet<UObject*>(DerivedResults)).Num() == 0);

		TArray<UObject*> NonDerivedResults;
		GetObjectsOfClass(UObjectPtrAbstractTestClass::StaticClass(), NonDerivedResults, /*bIncludeDerivedClasses*/ false);
		CHECK(TSet<UObject*>(Objects).Intersect(TSet<UObject*>(NonDerivedResults)).Num() == 0);
	}

	// Destroy objects from the start, middle and end of the class list
	TArray<UObject*> ObjectsToDestroy;
	for (int32 Index = 0; Index < NumObjects; Index += 2)
	{
		ObjectsToDestroy.Add(Objects[Index]);
	}
	TestObjects.Destroy(ObjectsToDestroy);
	for (UObject* Object : ObjectsToDestroy)
	{
		Objects.Remove(Object);
	}

	{
		// The garbage collection can also destroy objects of the class that existed before the test, so only the test objects are counted
		TArray<UObject*> Results;
		GetObjectsOfClass(UObjectPtrAbstractDerivedTestClass::StaticClass(), Results);
		CHECK(TSet<UObject*>(Results).Intersect(TSet<UObject*>(Objects)).Num() == Objects.Num());
		CHECK(TSet<UObject*>(Results).Num() == Results.Num());
		CHECK(Results.Num() <= ObjectsBefore.Num() + Objects.Num());

		int32 NumVisited = 0;
		ForEachObjectOfClass(UObjectPtrAbstractDerivedTestClass::StaticClass(), [&NumVisited](UObject* Object) { ++NumVisited; });
		CHECK(NumVisited == Results.Num());
	}
}

TEST_CASE("UE::CoreUObject::UObjectHash::SameNameGroups", "[CoreUObject][UObjectHash]")
{
	FTestObjects TestObjects;
	const FName SharedName(TEXT("HashTestSameName"));
	TArray<UObject*> Objects;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Objects.Add(TestObjects.New<UObjectPtrTestClass>(TestObjects.NewPackage(), SharedName));
	}

	// Destroying the first, a middle and the last object of a name group keeps the order of the others
	TestObjects.Destroy({ Objects[0], Objects[3], Objects[7] });
	TArray<UObject*> FoundObjects;
	CHECK(StaticFindAllObjectsFastInternal(FoundObjects, nullptr, SharedName));
	CHECK(FoundObjects == TArray<UObject*>({ Objects[1], Objects[2], Objects[4], Objects[5], Objects[6] }));
	CHECK(StaticFindFirstObject(UObjectPtrTestClass::StaticClass(), *SharedName.ToString()) == Objects[1]);

	// A renamed object moves to the name group of its new name
	const FName NewName(TEXT("HashTestRenamed"));
	REQUIRE(Objects[1]->Rename(*NewName.ToString(), nullptr, REN_DontCreateRedirectors));
	FoundObjects.Reset();
	CHECK(StaticFindAllObjectsFastInternal(FoundObjects, nullptr, SharedName));
	CHECK(FoundObjects == TArray<UObject*>({ Objects[2], Objects[4], Objects[5], Objects[6] }));
	CHECK(StaticFindObjectFast(nullptr, Objects[1]->GetOuter(), NewName) == Objects[1]);
	CHECK(StaticFindObjectFast(nullptr, Objects[1]->GetOuter(), SharedName) == nullptr);
}

TEST_CASE("UE::CoreUObject::UObjectHash::ManyObjects", "[CoreUObject][UObjectHash]")
{
	// Objects that other tests left behind are destroyed first, so they take no object slots and the collection at the end of this test does not change the count
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// More objects than the name hash and the outer hash have buckets when the object limit is low, as it is in programs, so both hashes split buckets
	constexpr int32 NumObjectsPerOuter = 1024;
	const int32 NumOuters = FMath::Min(144, GetMaxNumTestObjects() / (NumObjectsPerOuter + 1));
	if (NumOuters == 0)
	{
		SKIP("Not enough free object slots");
	}

	TArray<UObject*> ObjectsOfClassBefore;
	GetObjectsOfClass(UObjectPtrTestClass::StaticClass(), ObjectsOfClassBefore, false);

	TArray<UObject*> Outers;
	TArray<UObject*> Objects;
	{
		FTestObjects TestObjects;
		UPackage* Package = TestObjects.NewPackage();
		for (int32 OuterIndex = 0; OuterIndex < NumOuters; ++OuterIndex)
		{
			UObject* Outer = TestObjects.New<UObjectPtrTestClass>(Package, FName(TEXT("HashTestManyOuter"), OuterIndex + 1));
			Outers.Add(Outer);
			for (int32 Index = 0; Index < NumObjectsPerOuter; ++Index)
			{
				// Half of the objects share their name with an object in every other outer
				const FName Name = Index % 2 ? FName(TEXT("HashTestShared"), Index + 1) : FName(TEXT("HashTestUnique"), OuterIndex * NumObjectsPerOuter + Index + 1);
				Objects.Add(TestObjects.New<UObjectPtrTestClass>(Outer, Name));
			}
		}

		for (int32 OuterIndex = 0; OuterIndex < NumOuters; ++OuterIndex)
		{
			TSet<UObject*> ExpectedInners;
			for (int32 Index = 0; Index < NumObjectsPerOuter; ++Index)
			{
				UObject* Object = Objects[OuterIndex * NumObjectsPerOuter + Index];
				CHECK(StaticFindObjectFast(nullptr, Outers[OuterIndex], Object->GetFName()) == Object);
				ExpectedInners.Add(Object);
			}

			TArray<UObject*> Results;
			GetObjectsWithOuter(Outers[OuterIndex], Results, EGetObjectsFlags::None);
			CHECK(Results.Num() == NumObjectsPerOuter);
			CHECK(ExpectedInners.Difference(TSet<UObject*>(Results)).Num() == 0);
		}

		// The object list of the class holds every outer and every object
		TArray<UObject*> ObjectsOfClass;
		GetObjectsOfClass(UObjectPtrTestClass::StaticClass(), ObjectsOfClass, false);
		CHECK(ObjectsOfClass.Num() == ObjectsOfClassBefore.Num() + NumOuters * (NumObjectsPerOuter + 1));

		TArray<UObject*> SharedNameObjects;
		CHECK(StaticFindAllObjectsFastInternal(SharedNameObjects, nullptr, FName(TEXT("HashTestShared"), 2)));
		CHECK(SharedNameObjects.Num() == NumOuters);

		TArray<UObject*> UniqueNameObjects;
		CHECK(StaticFindAllObjectsFastInternal(UniqueNameObjects, nullptr, Objects[2]->GetFName()));
		CHECK(UniqueNameObjects == TArray<UObject*>({ Objects[2] }));

		FNullOutputDevice OutputDevice;
		LogHashStatistics(OutputDevice, false);
		LogHashOuterStatistics(OutputDevice, false);
		LogHashMemoryOverheadStatistics(OutputDevice, EObjectMemoryOverheadOptions::ShowIndividualStats);
		CHECK(OutputDevice.NumLines > 0);

		ShrinkUObjectHashTables();
		CHECK(StaticFindObjectFast(nullptr, Outers[0], Objects[1]->GetFName()) == Objects[1]);
	}

	// All test objects have been destroyed
	TArray<UObject*> ObjectsOfClassAfter;
	GetObjectsOfClass(UObjectPtrTestClass::StaticClass(), ObjectsOfClassAfter, false);
	CHECK(ObjectsOfClassAfter.Num() == ObjectsOfClassBefore.Num());

	TArray<UObject*> SharedNameObjects;
	StaticFindAllObjectsFastInternal(SharedNameObjects, nullptr, FName(TEXT("HashTestShared"), 2));
	CHECK(SharedNameObjects.Num() == 0);
}

TEST_CASE("UE::CoreUObject::UObjectHash::ManyOuters", "[CoreUObject][UObjectHash]")
{
	// More outers than the hash of the inner groups has buckets when the object limit is low, as it is in programs, so the hash splits buckets
	const int32 NumOuters = FMath::Min(20000, GetMaxNumTestObjects() / 2);
	if (NumOuters == 0)
	{
		SKIP("Not enough free object slots");
	}

	FTestObjects TestObjects;
	UPackage* Package = TestObjects.NewPackage();
	TArray<UObject*> Outers;
	TArray<UObject*> Inners;
	for (int32 OuterIndex = 0; OuterIndex < NumOuters; ++OuterIndex)
	{
		UObject* Outer = TestObjects.New<UObjectPtrTestClass>(Package, FName(TEXT("HashTestManyOuters"), OuterIndex + 1));
		Outers.Add(Outer);
		Inners.Add(TestObjects.New<UObjectPtrTestClass>(Outer, TEXT("HashTestInner")));
	}

	int32 NumCorrectOuters = 0;
	for (int32 OuterIndex = 0; OuterIndex < NumOuters; ++OuterIndex)
	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Outers[OuterIndex], Results, EGetObjectsFlags::None);
		NumCorrectOuters += Results == TArray<UObject*>({ Inners[OuterIndex] }) ? 1 : 0;
	}
	CHECK(NumCorrectOuters == NumOuters);

	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Package, Results, EGetObjectsFlags::None);
		CHECK(Results == Outers);

		Results.Reset();
		GetObjectsWithOuter(Package, Results, EGetObjectsFlags::IncludeNestedObjects);
		CHECK(Results.Num() == NumOuters * 2);

		int32 NumVisited = 0;
		ForEachObjectWithOuterBreakable(Package, [&NumVisited](UObject* Object) { return ++NumVisited < 3; }, EGetObjectsFlags::IncludeNestedObjects);
		CHECK(NumVisited == FMath::Min(3, NumOuters * 2));
	}

	// The inner of every second outer is destroyed, which removes the inner group of that outer
	TArray<UObject*> ObjectsToDestroy;
	for (int32 OuterIndex = 0; OuterIndex < NumOuters; OuterIndex += 2)
	{
		ObjectsToDestroy.Add(Inners[OuterIndex]);
	}
	TestObjects.Destroy(ObjectsToDestroy);

	NumCorrectOuters = 0;
	for (int32 OuterIndex = 0; OuterIndex < NumOuters; ++OuterIndex)
	{
		TArray<UObject*> Results;
		GetObjectsWithOuter(Outers[OuterIndex], Results, EGetObjectsFlags::None);
		const bool bHasInner = OuterIndex % 2 != 0;
		NumCorrectOuters += (bHasInner ? Results == TArray<UObject*>({ Inners[OuterIndex] }) : Results.IsEmpty()) ? 1 : 0;
		// An outer that lost its inner can get a new one
		if (!bHasInner && OuterIndex % 64 == 0)
		{
			UObject* NewInner = TestObjects.New<UObjectPtrTestClass>(Outers[OuterIndex], TEXT("HashTestNewInner"));
			CHECK(FindObjectWithOuter(Outers[OuterIndex]) == NewInner);
		}
	}
	CHECK(NumCorrectOuters == NumOuters);
}

} // namespace UE::CoreUObject::Private::UObjectHashTest

#endif // WITH_LOW_LEVEL_TESTS
