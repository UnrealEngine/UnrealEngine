// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Misc/ScopedCVar.h"
#include "MyAutoRTFMTestObject.h"
#include "Tests/EnsureScope.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

#include "Catch2Includes.h"

#include <chrono>
#include <thread>

// These tests cover the UObject hash table queries when called from within a
// transaction. The hash tables are only ever accessed in the open, so results
// are gathered in the open and handed back to the closed, and callbacks are
// called in the closed after the hash tables lock has been released.

namespace
{

// Returns a new unique name, so that objects found by a global name search are
// not confused with those created by other tests, or by other runs of the same
// test case body (Catch2 runs the body once for each section).
FName MakeTestName()
{
	static int32 Counter = 0;
	return FName(*FString::Printf(TEXT("UObjectHashTests_%d"), Counter++));
}

// Creates a new package with a unique name. Catch2 runs the body of a test case
// once for each section, so each run needs its own package.
UPackage* CreateTestPackage()
{
	static int32 Counter = 0;
	return CreatePackage(*FString::Printf(TEXT("/Temp/UObjectHashTests_%d"), Counter++));
}

// Calls Func within a transaction, then has another thread access the hash
// tables while the transaction is still in progress. If Func had left the hash
// tables lock held by the transaction, the other thread would block until the
// transaction ended, and the wait would time out.
template <typename FuncType>
void RequireHashTablesUnlockedAfter(AUTORTFM_IMPLICIT_ENABLE FuncType&& Func)
{
	using namespace std::chrono_literals;

	// The other thread only accesses the hash tables once, so a retried
	// transaction would not exercise the contention again.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	UObject* const Outer = NewObject<UMyAutoRTFMTestObject>();
	AutoRTFMTestUtils::FEvent StartEvent;
	AutoRTFMTestUtils::FEvent EndEvent;

	std::thread OtherThread([&]
	{
		StartEvent.Wait();
		TArray<UObject*> Objects;
		GetObjectsWithOuter(Outer, Objects);
		EndEvent.Signal();
	});

	bool bOtherThreadFinished = false;
	AutoRTFM::Testing::Commit([&]
	{
		Func();
		StartEvent.Signal();
		bOtherThreadFinished = EndEvent.Wait(10s);
	});

	// If the wait timed out, the other thread is unblocked once the transaction
	// releases its locks, so joining here cannot deadlock.
	OtherThread.join();

	REQUIRE(bOtherThreadFinished);
}

} // anonymous namespace

TEST_CASE("UObjectHash.FindObjectWithOuter")
{
	UMyAutoRTFMTestObject* const Outer = NewObject<UMyAutoRTFMTestObject>();
	const FName Name = MakeTestName();

	SECTION("Commit")
	{
		UObject* Inner = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Inner = NewObject<UMyAutoRTFMTestObject>(Outer, Name);
			REQUIRE(FindObjectWithOuter(Outer, nullptr, Name) == Inner);
			REQUIRE(FindObjectWithOuter(Outer, UMyAutoRTFMTestObject::StaticClass()) == Inner);
			REQUIRE(FindObjectWithOuter(Outer, UPackage::StaticClass()) == nullptr);
		});
		REQUIRE(FindObjectWithOuter(Outer, nullptr, Name) == Inner);
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UObject* const Inner = NewObject<UMyAutoRTFMTestObject>(Outer, Name);
			REQUIRE(FindObjectWithOuter(Outer, nullptr, Name) == Inner);
			REQUIRE(FindObjectWithOuter(Outer) == Inner);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(FindObjectWithOuter(Outer, nullptr, Name) == nullptr);
		REQUIRE(FindObjectWithOuter(Outer) == nullptr);
	}
}

TEST_CASE("UObjectHash.StaticFindFirstObjectFastInternal")
{
	const FName Name = MakeTestName();

	SECTION("Commit")
	{
		UObject* Object = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Object = NewObject<UMyAutoRTFMTestObject>(GetTransientPackage(), Name);
			REQUIRE(StaticFindFirstObjectFastInternal(UMyAutoRTFMTestObject::StaticClass(), Name) == Object);
		});
		REQUIRE(StaticFindFirstObjectFastInternal(UMyAutoRTFMTestObject::StaticClass(), Name) == Object);
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UObject* const Object = NewObject<UMyAutoRTFMTestObject>(GetTransientPackage(), Name);
			REQUIRE(StaticFindFirstObjectFastInternal(UMyAutoRTFMTestObject::StaticClass(), Name) == Object);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(StaticFindFirstObjectFastInternal(UMyAutoRTFMTestObject::StaticClass(), Name) == nullptr);
	}
}

TEST_CASE("UObjectHash.StaticFindAllObjectsFastInternal")
{
	const FName Name = MakeTestName();

	// Results must be appended to the existing contents of the array.
	TArray<UObject*> Results{nullptr};

	SECTION("Commit")
	{
		UObject* Object = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Object = NewObject<UMyAutoRTFMTestObject>(GetTransientPackage(), Name);
			REQUIRE(StaticFindAllObjectsFastInternal(Results, UMyAutoRTFMTestObject::StaticClass(), Name));
		});
		REQUIRE(Results == TArray<UObject*>{nullptr, Object});
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UObject* const Object = NewObject<UMyAutoRTFMTestObject>(GetTransientPackage(), Name);
			REQUIRE(StaticFindAllObjectsFastInternal(Results, UMyAutoRTFMTestObject::StaticClass(), Name));
			REQUIRE(Results == TArray<UObject*>{nullptr, Object});
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Results == TArray<UObject*>{nullptr});
		REQUIRE(!StaticFindAllObjectsFastInternal(Results, UMyAutoRTFMTestObject::StaticClass(), Name));
	}
}

TEST_CASE("UObjectHash.GetObjectsWithOuter")
{
	UMyAutoRTFMTestObject* const Outer = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObject* const Existing = NewObject<UMyAutoRTFMTestObject>(Outer);
	UMyAutoRTFMTestObject* const Nested = NewObject<UMyAutoRTFMTestObject>(Existing);

	// Results must be appended to the existing contents of the array.
	TArray<UObject*> Results{nullptr};

	SECTION("Commit")
	{
		UObject* Created = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Created = NewObject<UMyAutoRTFMTestObject>(Outer);
			GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::None);
		});
		REQUIRE(Results.Num() == 3);
		REQUIRE(Results[0] == nullptr);
		REQUIRE(Results.Contains(Existing));
		REQUIRE(Results.Contains(Created));
	}

	SECTION("Commit, IncludeNestedObjects")
	{
		AutoRTFM::Testing::Commit([&]
		{
			GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::IncludeNestedObjects);
		});
		REQUIRE(Results.Num() == 3);
		REQUIRE(Results[0] == nullptr);
		REQUIRE(Results.Contains(Existing));
		REQUIRE(Results.Contains(Nested));
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UObject* const Created = NewObject<UMyAutoRTFMTestObject>(Outer);
			GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::None);
			REQUIRE(Results.Num() == 3);
			REQUIRE(Results.Contains(Created));
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Results == TArray<UObject*>{nullptr});

		GetObjectsWithOuter(Outer, Results, EGetObjectsFlags::None);
		REQUIRE(Results == TArray<UObject*>{nullptr, Existing});
	}
}

TEST_CASE("UObjectHash.ForEachObjectWithOuter")
{
	UMyAutoRTFMTestObject* const Outer = NewObject<UMyAutoRTFMTestObject>();
	NewObject<UMyAutoRTFMTestObject>(Outer);
	NewObject<UMyAutoRTFMTestObject>(Outer);

	int Count = 0;

	SECTION("Commit")
	{
		AutoRTFM::Testing::Commit([&]
		{
			NewObject<UMyAutoRTFMTestObject>(Outer);
			ForEachObjectWithOuter(Outer, [&](UObject*) { Count++; }, EGetObjectsFlags::None);
		});
		REQUIRE(Count == 3);
	}

	SECTION("Abort")
	{
		// The operation is called in the closed, so its writes are rolled back.
		AutoRTFM::Testing::Abort([&]
		{
			NewObject<UMyAutoRTFMTestObject>(Outer);
			ForEachObjectWithOuter(Outer, [&](UObject*) { Count++; }, EGetObjectsFlags::None);
			REQUIRE(Count == 3);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Count == 0);

		ForEachObjectWithOuter(Outer, [&](UObject*) { Count++; }, EGetObjectsFlags::None);
		REQUIRE(Count == 2);
	}

	SECTION("Breakable")
	{
		AutoRTFM::Testing::Commit([&]
		{
			ForEachObjectWithOuterBreakable(Outer, [&](UObject*) { Count++; return false; }, EGetObjectsFlags::None);
		});
		REQUIRE(Count == 1);
	}
}

TEST_CASE("UObjectHash.GetObjectsWithPackage")
{
	UPackage* const Package = CreateTestPackage();
	UMyAutoRTFMTestObject* const Existing = NewObject<UMyAutoRTFMTestObject>(Package);

	// Results must be appended to the existing contents of the array.
	TArray<UObject*> Results{nullptr};

	SECTION("Commit")
	{
		UObject* Created = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Created = NewObject<UMyAutoRTFMTestObject>(Package);
			GetObjectsWithPackage(Package, Results, EGetObjectsFlags::None);
		});
		REQUIRE(Results.Num() == 3);
		REQUIRE(Results[0] == nullptr);
		REQUIRE(Results.Contains(Existing));
		REQUIRE(Results.Contains(Created));
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UObject* const Created = NewObject<UMyAutoRTFMTestObject>(Package);
			GetObjectsWithPackage(Package, Results, EGetObjectsFlags::None);
			REQUIRE(Results.Num() == 3);
			REQUIRE(Results.Contains(Created));
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Results == TArray<UObject*>{nullptr});

		GetObjectsWithPackage(Package, Results, EGetObjectsFlags::None);
		REQUIRE(Results == TArray<UObject*>{nullptr, Existing});
	}

	SECTION("ForEachObjectWithPackage, Breakable")
	{
		NewObject<UMyAutoRTFMTestObject>(Package);
		int Count = 0;
		AutoRTFM::Testing::Commit([&]
		{
			ForEachObjectWithPackage(Package, [&](UObject*) { Count++; return false; }, EGetObjectsFlags::None);
		});
		REQUIRE(Count == 1);
	}
}

TEST_CASE("UObjectHash.ForEachObjectOfClass")
{
	UMyAutoRTFMTestObject* const Existing = NewObject<UMyAutoRTFMTestObject>();
	UClass* const Class = UMyAutoRTFMTestObject::StaticClass();

	SECTION("GetObjectsOfClass, Commit")
	{
		TArray<UObject*> Results;
		UObject* Created = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Created = NewObject<UMyAutoRTFMTestObject>();
			GetObjectsOfClass(Class, Results);
		});
		REQUIRE(Results.Contains(Existing));
		REQUIRE(Results.Contains(Created));
	}

	SECTION("GetObjectsOfClass, Abort")
	{
		TArray<UObject*> Results;
		UObject* Created = nullptr;
		AutoRTFM::Testing::Abort([&]
		{
			Created = NewObject<UMyAutoRTFMTestObject>();
			GetObjectsOfClass(Class, Results);
			REQUIRE(Results.Contains(Existing));
			REQUIRE(Results.Contains(Created));
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Results.IsEmpty());
	}

	SECTION("ForEachObjectOfClass, Abort")
	{
		// The operation is called in the closed, so its writes are rolled back.
		bool bFoundExisting = false;
		AutoRTFM::Testing::Abort([&]
		{
			ForEachObjectOfClass(Class, [&](UObject* Object) { bFoundExisting |= Object == Existing; });
			REQUIRE(bFoundExisting);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(!bFoundExisting);
	}

	SECTION("ForEachObjectOfClasses, Commit")
	{
		const UClass* const Classes[] = {UPackage::StaticClass(), Class};
		bool bFoundExisting = false;
		bool bFoundCreated = false;
		AutoRTFM::Testing::Commit([&]
		{
			UObject* const Created = NewObject<UMyAutoRTFMTestObject>();
			ForEachObjectOfClasses(Classes, [&](UObject* Object)
			{
				bFoundExisting |= Object == Existing;
				bFoundCreated |= Object == Created;
			});
		});
		REQUIRE(bFoundExisting);
		REQUIRE(bFoundCreated);
	}

	SECTION("ForEachObjectOfClasses, Abort")
	{
		const UClass* const Classes[] = {Class};
		bool bFoundExisting = false;
		AutoRTFM::Testing::Abort([&]
		{
			ForEachObjectOfClasses(Classes, [&](UObject* Object) { bFoundExisting |= Object == Existing; });
			REQUIRE(bFoundExisting);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(!bFoundExisting);
	}
}

TEST_CASE("UObjectHash.GetDerivedClasses")
{
	// Results must be appended to the existing contents of the array.
	TArray<UClass*> Results{nullptr};

	SECTION("Commit")
	{
		AutoRTFM::Testing::Commit([&]
		{
			GetDerivedClasses(UObject::StaticClass(), Results, /* bRecursive */ false);
		});
		REQUIRE(Results[0] == nullptr);
		REQUIRE(Results.Contains(UMyAutoRTFMTestObject::StaticClass()));
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			GetDerivedClasses(UObject::StaticClass(), Results, /* bRecursive */ true);
			REQUIRE(Results.Contains(UMyAutoRTFMTestObject::StaticClass()));
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Results == TArray<UClass*>{nullptr});
	}
}

TEST_CASE("UObjectHash.GetAllDerivedClasses")
{
	const TMap<UClass*, TSet<UClass*>> Expected = GetAllDerivedClasses();

	AutoRTFM::Testing::Commit([&]
	{
		const TMap<UClass*, TSet<UClass*>> Classes = GetAllDerivedClasses();
		REQUIRE(Classes.Num() == Expected.Num());
		const TSet<UClass*>* const DerivedFromObject = Classes.Find(UObject::StaticClass());
		REQUIRE(DerivedFromObject);
		REQUIRE(DerivedFromObject->Contains(UMyAutoRTFMTestObject::StaticClass()));
	});
}

TEST_CASE("UObjectHash.ClassHasInstancesAsyncLoading")
{
	AutoRTFM::Testing::Commit([&]
	{
		REQUIRE(!ClassHasInstancesAsyncLoading(UMyAutoRTFMTestObject::StaticClass()));
	});
}

TEST_CASE("UObjectHash.GetRegisteredClassesVersionNumber")
{
	const uint64 AllClassesVersion = GetRegisteredClassesVersionNumber();
	const uint64 NativeClassesVersion = GetRegisteredNativeClassesVersionNumber();

	AutoRTFM::Testing::Commit([&]
	{
		REQUIRE(GetRegisteredClassesVersionNumber() == AllClassesVersion);
		REQUIRE(GetRegisteredNativeClassesVersionNumber() == NativeClassesVersion);
	});
}

// HashObjectExternalPackage() and UnhashObjectExternalPackage() are the only
// hash table functions that write the tables on behalf of a transaction. They
// make the change in the open and register an abort handler that restores the
// previous external package. They are not exported from CoreUObject, so they
// are exercised through UObjectBase::SetExternalPackage(), which calls
// HashObjectExternalPackage() for a non-null package and
// UnhashObjectExternalPackage() for a null package, and through NewObject() with
// an external package, which calls SetExternalPackage() during allocation.
TEST_CASE("UObjectHash.HashObjectExternalPackage")
{
	UPackage* const PackageA = CreateTestPackage();
	UPackage* const PackageB = CreateTestPackage();
	UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();

	// Returns true if Package's object list contains Object. This checks the
	// package to object map, whereas GetExternalPackage() checks the object to
	// package map, and both must be restored together.
	auto IsInPackage = [](UPackage* InPackage, UObject* InObject)
	{
		TArray<UObject*> Results;
		GetObjectsWithPackage(InPackage, Results, EGetObjectsFlags::None);
		return Results.Contains(InObject);
	};

	SECTION("Commit(Set)")
	{
		AutoRTFM::Testing::Commit([&]
		{
			Object->SetExternalPackage(PackageA);
			REQUIRE(Object->GetExternalPackage() == PackageA);
		});
		REQUIRE(Object->GetExternalPackage() == PackageA);
		REQUIRE(Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(IsInPackage(PackageA, Object));
	}

	SECTION("Commit(Replace)")
	{
		Object->SetExternalPackage(PackageA);
		AutoRTFM::Testing::Commit([&]
		{
			Object->SetExternalPackage(PackageB);
			REQUIRE(Object->GetExternalPackage() == PackageB);
		});
		REQUIRE(Object->GetExternalPackage() == PackageB);
		REQUIRE(!IsInPackage(PackageA, Object));
		REQUIRE(IsInPackage(PackageB, Object));
	}

	SECTION("Commit(Set, Unset)")
	{
		AutoRTFM::Testing::Commit([&]
		{
			Object->SetExternalPackage(PackageA);
			Object->SetExternalPackage(nullptr);
			REQUIRE(Object->GetExternalPackage() == nullptr);
		});
		REQUIRE(Object->GetExternalPackage() == nullptr);
		REQUIRE(!Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(!IsInPackage(PackageA, Object));
	}

	SECTION("Abort(Set)")
	{
		AutoRTFM::Testing::Abort([&]
		{
			Object->SetExternalPackage(PackageA);
			REQUIRE(Object->GetExternalPackage() == PackageA);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Object->GetExternalPackage() == nullptr);
		REQUIRE(!Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(!IsInPackage(PackageA, Object));
	}

	SECTION("Abort(Replace)")
	{
		Object->SetExternalPackage(PackageA);
		AutoRTFM::Testing::Abort([&]
		{
			Object->SetExternalPackage(PackageB);
			REQUIRE(Object->GetExternalPackage() == PackageB);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Object->GetExternalPackage() == PackageA);
		REQUIRE(Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(IsInPackage(PackageA, Object));
		REQUIRE(!IsInPackage(PackageB, Object));
	}

	SECTION("Abort(Unset)")
	{
		Object->SetExternalPackage(PackageA);
		AutoRTFM::Testing::Abort([&]
		{
			Object->SetExternalPackage(nullptr);
			REQUIRE(Object->GetExternalPackage() == nullptr);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Object->GetExternalPackage() == PackageA);
		REQUIRE(Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(IsInPackage(PackageA, Object));
	}

	SECTION("Abort(Set, Unset)")
	{
		AutoRTFM::Testing::Abort([&]
		{
			Object->SetExternalPackage(PackageA);
			Object->SetExternalPackage(nullptr);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Object->GetExternalPackage() == nullptr);
		REQUIRE(!Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(!IsInPackage(PackageA, Object));
	}

	SECTION("Abort(Replace, Unset)")
	{
		// Each assignment registers its own abort handler. The handlers run in
		// reverse order, each expecting the package assigned by its own call,
		// so together they walk the object back to its original package.
		Object->SetExternalPackage(PackageA);
		AutoRTFM::Testing::Abort([&]
		{
			Object->SetExternalPackage(PackageB);
			Object->SetExternalPackage(nullptr);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Object->GetExternalPackage() == PackageA);
		REQUIRE(Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(IsInPackage(PackageA, Object));
		REQUIRE(!IsInPackage(PackageB, Object));
	}

	SECTION("Commit(Set, Transact(Replace, Abort))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			Object->SetExternalPackage(PackageA);
			const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				Object->SetExternalPackage(PackageB);
				AutoRTFM::AbortTransaction();
			});
			REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
			REQUIRE(Object->GetExternalPackage() == PackageA);
		});
		REQUIRE(Object->GetExternalPackage() == PackageA);
		REQUIRE(IsInPackage(PackageA, Object));
		REQUIRE(!IsInPackage(PackageB, Object));
	}

	SECTION("Abort(Transact(Set))")
	{
		// Aborting the outer transaction also rolls back the assignment made by
		// the committed inner transaction.
		AutoRTFM::Testing::Abort([&]
		{
			const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				Object->SetExternalPackage(PackageA);
			});
			REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
			REQUIRE(Object->GetExternalPackage() == PackageA);
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Object->GetExternalPackage() == nullptr);
		REQUIRE(!Object->HasAnyFlags(RF_HasExternalPackage));
		REQUIRE(!IsInPackage(PackageA, Object));
	}

	SECTION("Commit(NewObject(ExternalPackage))")
	{
		UMyAutoRTFMTestObject* Created = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Created = NewObject<UMyAutoRTFMTestObject>(GetTransientPackage(), UMyAutoRTFMTestObject::StaticClass(), NAME_None, RF_NoFlags, nullptr, false, nullptr, PackageA);
			REQUIRE(Created->GetExternalPackage() == PackageA);
		});
		REQUIRE(Created->GetExternalPackage() == PackageA);
		REQUIRE(IsInPackage(PackageA, Created));
		Created->SetExternalPackage(nullptr);
	}

	SECTION("Abort(NewObject(ExternalPackage))")
	{
		// The object is recorded in the open, as writes made in the closed are
		// rolled back. Only its address is compared after the abort.
		UObject* Created = nullptr;
		AutoRTFM::Testing::Abort([&]
		{
			UMyAutoRTFMTestObject* const NewlyCreated = NewObject<UMyAutoRTFMTestObject>(GetTransientPackage(), UMyAutoRTFMTestObject::StaticClass(), NAME_None, RF_NoFlags, nullptr, false, nullptr, PackageA);
			REQUIRE(NewlyCreated->GetExternalPackage() == PackageA);
			AutoRTFM::Open([&]
			{
				Created = NewlyCreated;
			});
			AutoRTFM::AbortTransaction();
		});
		REQUIRE(Created != nullptr);
		REQUIRE(!IsInPackage(PackageA, Created));
	}

	Object->SetExternalPackage(nullptr);
}

TEST_CASE("UObjectHash.TransactionDoesNotHoldLock")
{
	UMyAutoRTFMTestObject* const Outer = NewObject<UMyAutoRTFMTestObject>();
	const FName Name = MakeTestName();
	UMyAutoRTFMTestObject* const Inner = NewObject<UMyAutoRTFMTestObject>(Outer, Name);
	UPackage* const Package = CreateTestPackage();

	SECTION("NewObject")
	{
		RequireHashTablesUnlockedAfter([&] { NewObject<UMyAutoRTFMTestObject>(); });
	}

	SECTION("FindObject")
	{
		RequireHashTablesUnlockedAfter([&] { REQUIRE(FindObject<UMyAutoRTFMTestObject>(Outer, *Name.ToString()) == Inner); });
	}

	SECTION("FindObjectWithOuter")
	{
		RequireHashTablesUnlockedAfter([&] { REQUIRE(FindObjectWithOuter(Outer) == Inner); });
	}

	SECTION("StaticFindFirstObjectFastInternal")
	{
		RequireHashTablesUnlockedAfter([&] { REQUIRE(StaticFindFirstObjectFastInternal(nullptr, Name) == Inner); });
	}

	SECTION("StaticFindAllObjectsFastInternal")
	{
		RequireHashTablesUnlockedAfter([&]
		{
			TArray<UObject*> Results;
			REQUIRE(StaticFindAllObjectsFastInternal(Results, nullptr, Name));
		});
	}

	SECTION("GetObjectsWithOuter")
	{
		RequireHashTablesUnlockedAfter([&]
		{
			TArray<UObject*> Results;
			GetObjectsWithOuter(Outer, Results);
		});
	}

	SECTION("ForEachObjectWithOuter")
	{
		RequireHashTablesUnlockedAfter([&] { ForEachObjectWithOuter(Outer, [](UObject*) {}); });
	}

	SECTION("GetObjectsWithPackage")
	{
		RequireHashTablesUnlockedAfter([&]
		{
			TArray<UObject*> Results;
			GetObjectsWithPackage(Package, Results);
		});
	}

	SECTION("ForEachObjectOfClass")
	{
		RequireHashTablesUnlockedAfter([&] { ForEachObjectOfClass(UMyAutoRTFMTestObject::StaticClass(), [](UObject*) {}); });
	}

	SECTION("ForEachObjectOfClasses")
	{
		const UClass* const Classes[] = {UMyAutoRTFMTestObject::StaticClass()};
		RequireHashTablesUnlockedAfter([&] { ForEachObjectOfClasses(Classes, [](UObject*) {}); });
	}

	SECTION("GetDerivedClasses")
	{
		RequireHashTablesUnlockedAfter([&]
		{
			TArray<UClass*> Results;
			GetDerivedClasses(UObject::StaticClass(), Results);
		});
	}

	SECTION("GetAllDerivedClasses")
	{
		RequireHashTablesUnlockedAfter([&] { GetAllDerivedClasses(); });
	}

	SECTION("ClassHasInstancesAsyncLoading")
	{
		RequireHashTablesUnlockedAfter([&] { ClassHasInstancesAsyncLoading(UMyAutoRTFMTestObject::StaticClass()); });
	}

	SECTION("SetExternalPackage")
	{
		RequireHashTablesUnlockedAfter([&]
		{
			Inner->SetExternalPackage(Package);
			REQUIRE(Inner->GetExternalPackage() == Package);
			Inner->SetExternalPackage(nullptr);
		});
	}

	SECTION("Rename")
	{
		RequireHashTablesUnlockedAfter([&] { REQUIRE(Inner->Rename(*MakeTestName().ToString())); });
	}
}
