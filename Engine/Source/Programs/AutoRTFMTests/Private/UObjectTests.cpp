// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "ScopedGuard.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/MallocLeakDetection.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "MyAutoRTFMTestObject.h"
#include "MyAutoRTFMTestObjectWithSubObjects.h"
#include "Misc/ScopeExit.h"
#include "UObject/GarbageCollection.h"
#include "UObject/GCObject.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/ReachabilityAnalysis.h"
#include "UObject/UObjectAnnotation.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/WeakObjectPtr.h"

#include "Catch2Includes.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

TEST_CASE("UObject.NewObject")
{
	SECTION("Create")
	{
		UMyAutoRTFMTestObject* Object = nullptr;

		AutoRTFM::Testing::Commit([&]
		{
			Object = NewObject<UMyAutoRTFMTestObject>();
		});

		REQUIRE(nullptr != Object);
		REQUIRE(42 == Object->Value);
	}

	SECTION("Abort")
	{
		UMyAutoRTFMTestObject* Object = nullptr;

		AutoRTFM::Testing::Abort([&]
		{
			Object = NewObject<UMyAutoRTFMTestObject>();
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(nullptr == Object);
	}
}

/** Moves the CDO of a class out of the way, so that the next GetDefaultObject constructs it as if it had never existed */
static void DiscardDefaultObject(UClass* Class)
{
	UObject* OldDefaultObject = Class->GetDefaultObject();
	OldDefaultObject->Rename(*MakeUniqueObjectName(GetTransientPackage(), Class).ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	OldDefaultObject->ClearFlags(RF_ClassDefaultObject | RF_ArchetypeObject | RF_Public);
	OldDefaultObject->RemoveFromRoot();
	OldDefaultObject->MarkAsGarbage();
	Class->SetDefaultObject(nullptr);
}

TEST_CASE("UObject.GetDefaultObjectConstructsDefaultObject")
{
	UClass* Class = UMyAutoRTFMTestObject::StaticClass();

	// The CDO of a compiled-in class cannot be constructed in a transaction, because its construction notifies the
	// package loader. Runtime-generated classes such as Verse classes skip that notification, so present the class as one.
	UPackage* Package = Class->GetOutermost();
	const bool bWasRuntimeGenerated = Package->HasAnyPackageFlags(PKG_RuntimeGenerated);
	Package->SetPackageFlags(PKG_RuntimeGenerated);
	ON_SCOPE_EXIT
	{
		if (!bWasRuntimeGenerated)
		{
			Package->ClearPackageFlags(PKG_RuntimeGenerated);
		}
	};

	SECTION("Commit")
	{
		DiscardDefaultObject(Class);

		UObject* DefaultObject = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			DefaultObject = Class->GetDefaultObject();
		});

		REQUIRE(DefaultObject != nullptr);
		REQUIRE(Class->GetDefaultObject(/*bCreateIfNeeded*/ false) == DefaultObject);
		REQUIRE(CastChecked<UMyAutoRTFMTestObject>(DefaultObject)->Value == 42);
	}

	SECTION("Abort")
	{
		DiscardDefaultObject(Class);

		AutoRTFM::Testing::Abort([&]
		{
			Class->GetDefaultObject();
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Class->GetDefaultObject(/*bCreateIfNeeded*/ false) == nullptr);
#if UE_WITH_THREADSAFE_CDO_CREATION
		// Transactions never claim construction ownership; if they ever do, an abort must not leave the claim behind. Asked
		// from another thread: this one would take a leftover claim for its own and construct the CDO, while any other
		// thread would wait for it forever.
		std::shared_ptr<std::atomic<UObject*>> CreatedDefaultObject = std::make_shared<std::atomic<UObject*>>(nullptr);
		std::thread Worker([Class, CreatedDefaultObject]
		{
			*CreatedDefaultObject = Class->GetDefaultObject();
		});
		const std::chrono::steady_clock::time_point GiveUpTime = std::chrono::steady_clock::now() + std::chrono::seconds(30);
		while (CreatedDefaultObject->load() == nullptr && std::chrono::steady_clock::now() < GiveUpTime)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		const bool bWorkerCreatedDefaultObject = CreatedDefaultObject->load() != nullptr;
		if (bWorkerCreatedDefaultObject)
		{
			Worker.join();
		}
		else
		{
			// Stuck waiting for a claim that is never released, which fails the test below; joining would hang the test
			// program instead. It stays blocked on the class past the end of the test.
			Worker.detach();
		}
		REQUIRE(bWorkerCreatedDefaultObject);
		REQUIRE(Class->GetDefaultObject(/*bCreateIfNeeded*/ false) == CreatedDefaultObject->load());
#else
		// Without the synchronization there is no claim to leave behind, and a thread other than the game thread may only create
		// a CDO while it holds the GC lock. The worker above would not, which Debug builds assert on.
		UObject* DefaultObject = Class->GetDefaultObject();
		REQUIRE(DefaultObject != nullptr);
		REQUIRE(Class->GetDefaultObject(/*bCreateIfNeeded*/ false) == DefaultObject);
#endif
	}

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /* bPerformFullPurge */ true);
}

TEST_CASE("UObject.NewObjectRetryAroundClassConstructor")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();
	UClass* Class = UMyAutoRTFMTestObject::StaticClass();
	Class->GetDefaultObject();

	static bool bRetried = false;
	static UClass::ClassConstructorType OriginalConstructor = nullptr;
	AutoRTFM::TScopedGuard<bool> RetryScope(bRetried, false);
	AutoRTFM::TScopedGuard<UClass::ClassConstructorType> OriginalScope(OriginalConstructor, Class->ClassConstructor);
	struct AUTORTFM_ENABLE FRetryConstructor
	{
		static void Invoke(const FObjectInitializer& Initializer)
		{
			if (!bRetried)
			{
				AutoRTFM::OnRetry([] { bRetried = true; });
				AutoRTFM::CascadingRetryTransaction();
			}
			OriginalConstructor(Initializer);
		}
	};
	AutoRTFM::TScopedGuard<UClass::ClassConstructorType> ConstructorScope(Class->ClassConstructor, FRetryConstructor::Invoke);

	UMyAutoRTFMTestObject* Constructed = nullptr;
	AutoRTFM::Testing::Commit([&]
	{
		Constructed = NewObject<UMyAutoRTFMTestObject>();
	});

	REQUIRE(bRetried);
	REQUIRE(Constructed != nullptr);
	REQUIRE(Constructed->Value == 42);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /* bPerformFullPurge */ true);
}

TEST_CASE("UObject.NewObjectOverwriteAroundClassConstructor")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();
	UClass* Class = UMyAutoRTFMTestObject::StaticClass();
	Class->GetDefaultObject();

	UMyAutoRTFMTestObject* Outer = NewObject<UMyAutoRTFMTestObject>();
	const TCHAR* Name = TEXT("OverwriteTarget");
	UMyAutoRTFMTestObject* Existing = NewObject<UMyAutoRTFMTestObject>(Outer, Name);
	Existing->Value = 7;
	const EInternalObjectFlags OriginalInternalFlags = Existing->GetInternalFlags();
	const FWeakObjectPtr WeakExisting(Existing);
	REQUIRE(Outer->Value == 55);
	REQUIRE(FindObject<UMyAutoRTFMTestObject>(Outer, Name) == Existing);

	enum class EAction { Abort, Retry, Forward };
	static EAction Action = EAction::Forward;
	static bool bRetried = false;
	static UClass::ClassConstructorType OriginalConstructor = nullptr;
	AutoRTFM::TScopedGuard<EAction> ActionScope(Action, EAction::Forward);
	AutoRTFM::TScopedGuard<bool> RetryScope(bRetried, false);
	AutoRTFM::TScopedGuard<UClass::ClassConstructorType> OriginalScope(OriginalConstructor, Class->ClassConstructor);
	struct AUTORTFM_ENABLE FOverwriteConstructor
	{
		static void Invoke(const FObjectInitializer& Initializer)
		{
			if (Action == EAction::Abort)
			{
				AutoRTFM::AbortTransaction();
			}
			if (Action == EAction::Retry && !bRetried)
			{
				AutoRTFM::OnRetry([] { bRetried = true; });
				AutoRTFM::CascadingRetryTransaction();
			}
			OriginalConstructor(Initializer);
		}
	};
	AutoRTFM::TScopedGuard<UClass::ClassConstructorType> ConstructorScope(Class->ClassConstructor, FOverwriteConstructor::Invoke);

	SECTION("Abort before constructor")
	{
		Action = EAction::Abort;
		AutoRTFM::Testing::Abort([&]
		{
			NewObject<UMyAutoRTFMTestObject>(Outer, Name);
		});

		REQUIRE(Existing->Value == 7);
		REQUIRE(Outer->Value == 55);
		REQUIRE(WeakExisting.Get() == Existing);
		REQUIRE(FindObject<UMyAutoRTFMTestObject>(Outer, Name) == Existing);
		REQUIRE(Existing->GetInternalFlags() == OriginalInternalFlags);
	}

	SECTION("Retry before constructor, then reconstruct")
	{
		Action = EAction::Retry;
		UMyAutoRTFMTestObject* Reconstructed = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			Reconstructed = NewObject<UMyAutoRTFMTestObject>(Outer, Name);
		});

		REQUIRE(bRetried);
		REQUIRE(Reconstructed == Existing);
		REQUIRE(FindObject<UMyAutoRTFMTestObject>(Outer, Name) == Existing);
		REQUIRE(!Existing->HasAnyInternalFlags(EInternalObjectFlags::PendingConstruction));
		REQUIRE(WeakExisting.Get() == Existing);
		REQUIRE(Existing->Value == 42);
		REQUIRE(Outer->Value == 68);
	}

	SECTION("Abort after constructor")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(NewObject<UMyAutoRTFMTestObject>(Outer, Name) == Existing);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Existing->Value == 7);
		REQUIRE(Outer->Value == 55);
		REQUIRE(WeakExisting.Get() == Existing);
		REQUIRE(FindObject<UMyAutoRTFMTestObject>(Outer, Name) == Existing);
		REQUIRE(Existing->GetInternalFlags() == OriginalInternalFlags);
	}

	SECTION("Abort overwrite of rooted object")
	{
		Existing->AddToRoot();
		ON_SCOPE_EXIT { Existing->RemoveFromRoot(); };
		const EInternalObjectFlags RootedFlags = Existing->GetInternalFlags();
		AutoRTFM::Testing::Abort([&]
		{
			NewObject<UMyAutoRTFMTestObject>(Outer, Name);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Existing->IsRooted());
		REQUIRE(Existing->GetInternalFlags() == RootedFlags);
		REQUIRE(Existing->Value == 7);
		REQUIRE(WeakExisting.Get() == Existing);
		REQUIRE(FindObject<UMyAutoRTFMTestObject>(Outer, Name) == Existing);
	}

	SECTION("Abort overwrite of garbage object")
	{
		Existing->MarkAsGarbage();
		ON_SCOPE_EXIT { Existing->ClearGarbage(); };
		const EInternalObjectFlags GarbageFlags = Existing->GetInternalFlags();
		AutoRTFM::Testing::Abort([&]
		{
			NewObject<UMyAutoRTFMTestObject>(Outer, Name);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Existing->GetInternalFlags() == GarbageFlags);
		REQUIRE(Existing->HasAnyFlags(RF_MirroredGarbage));
		REQUIRE(Existing->Value == 7);
	}

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /* bPerformFullPurge */ true);
}

TEST_CASE("UObject.NewObjectWithOuter")
{
	SECTION("Create")
	{
		UMyAutoRTFMTestObject* Outer = NewObject<UMyAutoRTFMTestObject>();
		UMyAutoRTFMTestObject* Object = nullptr;

		AutoRTFM::Testing::Commit([&]
		{
			Object = NewObject<UMyAutoRTFMTestObject>(Outer);
		});

		REQUIRE(nullptr != Object);
		REQUIRE(42 == Object->Value);
		REQUIRE(Object->IsInOuter(Outer));
		REQUIRE(55 == Outer->Value);
	}

	SECTION("Abort")
	{
		UMyAutoRTFMTestObject* Outer = NewObject<UMyAutoRTFMTestObject>();
		UMyAutoRTFMTestObject* Object = nullptr;

		AutoRTFM::Testing::Abort([&]
		{
			Object = NewObject<UMyAutoRTFMTestObject>(Outer);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(nullptr == Object);
		REQUIRE(42 == Outer->Value);
	}
}

// Constructing UObjects within a transaction must not leave a lock held for
// the remainder of the transaction. The transaction below constructs an
// object, then waits for another thread to allocate an object of its own. If
// the transaction were still holding a lock that StaticAllocateObject() needs,
// the other thread would block until the transaction ended and the wait would
// time out.
TEST_CASE("UObject.StaticAllocateObjectOnOtherThreadDuringTransaction")
{
	using namespace std::chrono_literals;

	// The other thread only allocates once, so a retried transaction would not
	// exercise the contention again.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	UClass* const Class = UMyAutoRTFMTestObject::StaticClass();
	AutoRTFMTestUtils::FEvent StartEvent;
	AutoRTFMTestUtils::FEvent EndEvent;
	UObject* OtherThreadObject = nullptr;

	std::thread OtherThread([&]
	{
		StartEvent.Wait();
		// Objects may only be created off the game thread while garbage
		// collection is prevented from running.
		FGCScopeGuard GCGuard;
		OtherThreadObject = StaticAllocateObject(Class, GetTransientPackage(), NAME_None, RF_NoFlags);
		EndEvent.Signal();
		// Run the class constructor so that the object is fully formed before
		// the garbage collector encounters it. This happens after signalling,
		// as construction may still contend with the transaction for locks
		// other than those taken by StaticAllocateObject().
		(*Class->ClassConstructor)(FObjectInitializer(OtherThreadObject, nullptr, EObjectInitializerOptions::None));
	});

	UMyAutoRTFMTestObject* FirstObject = nullptr;
	UMyAutoRTFMTestObject* SecondObject = nullptr;
	bool bOtherThreadFinished = false;

	AutoRTFM::Testing::Commit([&]
	{
		FirstObject = NewObject<UMyAutoRTFMTestObject>();
		StartEvent.Signal();
		SecondObject = NewObject<UMyAutoRTFMTestObject>();
		bOtherThreadFinished = EndEvent.Wait(10s);
	});

	// If the wait timed out, the other thread is unblocked once the transaction
	// releases its locks, so joining here cannot deadlock.
	OtherThread.join();

	REQUIRE(bOtherThreadFinished);
	REQUIRE(FirstObject);
	REQUIRE(SecondObject);
	REQUIRE(OtherThreadObject);
}

// Allocating a UObject in the open from within a transaction must not deadlock
// on, or corrupt, the state left behind by the objects that the transaction
// constructs in the closed before and after it.
TEST_CASE("UObject.StaticAllocateObjectInOpenDuringTransaction")
{
	// The object allocated in the open is not rolled back, so a retried
	// transaction would allocate a second object that is never constructed.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	UClass* const Class = UMyAutoRTFMTestObject::StaticClass();
	UMyAutoRTFMTestObject* FirstObject = nullptr;
	UMyAutoRTFMTestObject* SecondObject = nullptr;
	UObject* OpenObject = nullptr;

	AutoRTFM::Testing::Commit([&]
	{
		FirstObject = NewObject<UMyAutoRTFMTestObject>();
		AutoRTFM::Open([&]
		{
			OpenObject = StaticAllocateObject(Class, GetTransientPackage(), NAME_None, RF_NoFlags);
		});
		SecondObject = NewObject<UMyAutoRTFMTestObject>();
	});

	REQUIRE(FirstObject);
	REQUIRE(SecondObject);
	REQUIRE(OpenObject);
	REQUIRE(OpenObject != FirstObject);
	REQUIRE(OpenObject != SecondObject);
	REQUIRE(FindObjectWithOuter(GetTransientPackage(), nullptr, OpenObject->GetFName()) == OpenObject);

	// Run the class constructor so that the object is fully formed before the
	// garbage collector encounters it. This happens after the transaction, as
	// construction takes locks that the transaction holds until it completes.
	(*Class->ClassConstructor)(FObjectInitializer(OpenObject, nullptr, EObjectInitializerOptions::None));
}

TEST_CASE("UObject.Rename")
{
	const TCHAR* Cat = TEXT("Cat");
	const TCHAR* Dog = TEXT("Dog");
	const TCHAR* Bat = TEXT("Bat");
	UMyAutoRTFMTestObject* OuterA = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObject* OuterB = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObject* OuterC = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObject* Object = NewObject<UMyAutoRTFMTestObject>(OuterA, Cat);
	REQUIRE(Object->GetOuter() == OuterA);

	SECTION("Commit(Rename(Name))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(Dog, OuterA));
		});

		REQUIRE(Object->GetName() == Dog);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Abort(Rename(Name))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(Dog, OuterA));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Commit(Rename(Name), Rename(Name))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(Dog, OuterA));
			REQUIRE(Object->Rename(Bat, OuterA));
		});

		REQUIRE(Object->GetName() == Bat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Abort(Rename(Name), Rename(Name))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(Dog, OuterA));
			REQUIRE(Object->Rename(Bat, OuterA));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Commit(Rename(Name), Commit(Rename(Name)))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(Dog, OuterA));
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Object->Rename(Bat, OuterA));
			});
		});

		REQUIRE(Object->GetName() == Bat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Commit(Rename(Name), Abort(Rename(Name)))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(Dog, OuterA));
			AutoRTFM::Testing::Abort([&]
			{
				REQUIRE(Object->Rename(Bat, OuterA));
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(Object->GetName() == Dog);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Abort(Rename(Name), Commit(Rename(Name)))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(Bat, OuterA));
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Object->Rename(Dog, OuterA));
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Abort(Rename(Name), Commit(Rename(Name)))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(Bat, OuterA));
			AutoRTFM::Testing::Abort([&]
			{
				REQUIRE(Object->Rename(Dog, OuterA));
				AutoRTFM::AbortTransaction();
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Commit(Rename(Object))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterB);
	}

	SECTION("Abort(Rename(Object))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}
	
	SECTION("Commit(Rename(Object), Rename(Object))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			REQUIRE(Object->Rename(nullptr, OuterC));
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterC);
	}

	SECTION("Abort(Rename(Object), Rename(Object))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			REQUIRE(Object->Rename(nullptr, OuterC));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Commit(Rename(Object), Commit(Rename(Object)))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Object->Rename(nullptr, OuterC));
			});
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterC);
	}

	SECTION("Commit(Rename(Object), Abort(Rename(Object)))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			AutoRTFM::Testing::Abort([&]
			{
				REQUIRE(Object->Rename(nullptr, OuterC));
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterB);
	}

	SECTION("Abort(Rename(Object), Commit(Rename(Object)))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Object->Rename(nullptr, OuterC));
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}

	SECTION("Abort(Rename(Object), Commit(Rename(Object)))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(Object->Rename(nullptr, OuterB));
			AutoRTFM::Testing::Abort([&]
			{
				REQUIRE(Object->Rename(nullptr, OuterC));
				AutoRTFM::AbortTransaction();
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetName() == Cat);
		REQUIRE(Object->GetOuter() == OuterA);
	}
}

// This is a copy of the helper function in TestGarbageCollector.cpp.
int32 PerformGarbageCollectionWithIncrementalReachabilityAnalysis(TFunctionRef<bool(int32)> ReachabilityIterationCallback)
{
	int32 ReachabilityIterationIndex = 0;

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, false);

	while (IsIncrementalReachabilityAnalysisPending())
	{
		if (ReachabilityIterationCallback(ReachabilityIterationIndex))
		{
			break;
		}

		// Re-check if incremental rachability is still pending because the callback above could've triggered GC which would complete all iterations
		if (IsIncrementalReachabilityAnalysisPending())
		{
			PerformIncrementalReachabilityAnalysis(GetReachabilityAnalysisTimeLimit());
			ReachabilityIterationIndex++;
		}
	}

	if (IsIncrementalPurgePending())
	{
		IncrementalPurgeGarbage(false);
	}
	check(IsIncrementalPurgePending() == false);

	return ReachabilityIterationIndex + 1;
}

TEST_CASE("UObject.MarkAsReachable")
{
	// We need incremental reachability to be on.
	SetIncrementalReachabilityAnalysisEnabled(true);

	// Cache the original time limit.
	const float Original = GetReachabilityAnalysisTimeLimit();

	// And we need a super small time limit s that reachability analysis will definitely have started.
	SetReachabilityAnalysisTimeLimit(FLT_MIN);
	
	// We need to be sure we've done the static GC initialization before we start doing a garbage
	// collection.
	FGCObject::StaticInit();

	UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();

	// Somewhat ironically, garbage collection can leak memory.
	MALLOCLEAK_IGNORE_SCOPE();

	PerformGarbageCollectionWithIncrementalReachabilityAnalysis([Object](int32 index)
	{
		if (0 != index)
		{
			return true;
		}

		AutoRTFM::Testing::Commit([&]
		{
			Object->MarkAsReachable();
		});

		return false;
	});

	// Reset it back just incase another test required the original time limit.
	SetReachabilityAnalysisTimeLimit(Original);
}

TEST_CASE("UObject")
{
	SECTION("MarkAsGarbage")
	{
		UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();

		AutoRTFM::Testing::Commit([&]
		{
			Object->MarkAsGarbage();
		});

		REQUIRE(Object->HasAnyFlags(EObjectFlags::RF_MirroredGarbage));
		REQUIRE(Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage));
	}
	
	SECTION("ClearGarbage")
	{
		UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();
		Object->MarkAsGarbage();
		REQUIRE(Object->HasAnyFlags(EObjectFlags::RF_MirroredGarbage));
		REQUIRE(Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage));

		AutoRTFM::Testing::Commit([&]
		{
			Object->ClearGarbage();
		});
		
		REQUIRE(!Object->HasAnyFlags(EObjectFlags::RF_MirroredGarbage));
		REQUIRE(!Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage));
	}
	
	SECTION("MarkAsGarbage + ClearGarbage")
	{
		UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();

		AutoRTFM::Testing::Commit([&]
		{
			Object->MarkAsGarbage();
			Object->ClearGarbage();
		});

		REQUIRE(!Object->HasAnyFlags(EObjectFlags::RF_MirroredGarbage));
		REQUIRE(!Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage));
	}
	
	SECTION("Originally Garbage -> MarkAsGarbage + Abort")
	{
		UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();
		Object->MarkAsGarbage();

		// Check that we don't clear something as being garbage that was garbage before the transaction aborted!
		AutoRTFM::Testing::Abort([&]
		{
			Object->MarkAsGarbage();
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->HasAnyFlags(EObjectFlags::RF_MirroredGarbage));
		REQUIRE(Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage));
	}
	
	SECTION("ClearGarbage + Abort")
	{
		UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();

		// Check that we don't mark something as garbage that wasn't garbage before the transaction aborted!
		AutoRTFM::Testing::Abort([&]
		{
			Object->ClearGarbage();
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(!Object->HasAnyFlags(EObjectFlags::RF_MirroredGarbage));
		REQUIRE(!Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage));
	}
	
	SECTION("MarkAsGarbage + Async + Abort")
	{
		UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>();
		Object->SetInternalFlags(EInternalObjectFlags::Async);

		// Check that the async flag is recovered if we abort!
		AutoRTFM::Testing::Abort([&]
		{
			Object->MarkAsGarbage();
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->HasAnyInternalFlags(EInternalObjectFlags::Async));
	}
}

TEST_CASE("FUObjectAnnotationSparse.AddAnnotation")
{
	struct AUTORTFM_ENABLE FTestAnnotation
	{
		FTestAnnotation()
			: TestAnnotationNumber(42)
		{
		}

		int TestAnnotationNumber;

		bool IsDefault() const
		{
			return TestAnnotationNumber == 42;
		}

		bool operator==(const FTestAnnotation& Other) const
		{
			return Other.TestAnnotationNumber == TestAnnotationNumber;
		}
	};

	FUObjectAnnotationSparse<FTestAnnotation, true> AnnotationMap;
	
	UMyAutoRTFMTestObject* Key = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObject* Key2 = NewObject<UMyAutoRTFMTestObject>();

	FTestAnnotation ValueA;
	ValueA.TestAnnotationNumber = 10;

	FTestAnnotation ValueB;
	ValueB.TestAnnotationNumber = 20;

	FTestAnnotation ValueC;
	ValueC.TestAnnotationNumber = 30;

	SECTION("Add")
	{
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(FTestAnnotation() == AnnotationMap.GetAnnotation(Key));
				AnnotationMap.AddAnnotation(Key, ValueA);
				REQUIRE(ValueA == AnnotationMap.GetAnnotation(Key));
			});

			REQUIRE(ValueA == AnnotationMap.GetAnnotation(Key));
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				AnnotationMap.AddAnnotation(Key, ValueA);
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(FTestAnnotation() == AnnotationMap.GetAnnotation(Key));
		}
	}

	SECTION("Replace")
	{
		AnnotationMap.AddAnnotation(Key, ValueB);

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(ValueB == AnnotationMap.GetAnnotation(Key));
				AnnotationMap.AddAnnotation(Key, ValueA);
				REQUIRE(ValueA == AnnotationMap.GetAnnotation(Key));
			});

			REQUIRE(ValueA == AnnotationMap.GetAnnotation(Key));
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				AnnotationMap.AddAnnotation(Key, ValueA);
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(ValueB == AnnotationMap.GetAnnotation(Key));
		}
	}

	SECTION("Add, Commit(Remove), Get")
	{
		AnnotationMap.AddAnnotation(Key, ValueC);

		AutoRTFM::Testing::Commit([&]
		{
			AnnotationMap.RemoveAnnotation(Key);
			REQUIRE(AnnotationMap.GetAnnotation(Key) == FTestAnnotation{});
		});

		REQUIRE(AnnotationMap.GetAnnotation(Key) == FTestAnnotation{});
	}

	SECTION("Add, Abort(Remove), Get")
	{
		AnnotationMap.AddAnnotation(Key, ValueC);

		AutoRTFM::Testing::Abort([&]
		{
			AnnotationMap.RemoveAnnotation(Key);
			REQUIRE(AnnotationMap.GetAnnotation(Key) == FTestAnnotation{});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(AnnotationMap.GetAnnotation(Key) == ValueC);
	}

	SECTION("Add 1, Add 2, Commit(Get 1), Get 2")
	{
		AnnotationMap.AddAnnotation(Key,  ValueA);
		AnnotationMap.AddAnnotation(Key2, ValueB);

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(AnnotationMap.GetAnnotation(Key) == ValueA);
		});

		REQUIRE(AnnotationMap.GetAnnotation(Key2) == ValueB);
	}

	SECTION("Add 1, Add 2, Abort(Get 1), Get 2")
	{
		AnnotationMap.AddAnnotation(Key, ValueA);
		AnnotationMap.AddAnnotation(Key2, ValueB);

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AnnotationMap.GetAnnotation(Key) == ValueA);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(AnnotationMap.GetAnnotation(Key2) == ValueB);
	}

	SECTION("Add 1, Add 2, Open(Get 1), Get 2")
	{
		AnnotationMap.AddAnnotation(Key, ValueA);
		AnnotationMap.AddAnnotation(Key2, ValueB);

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Open([&]
			{
				REQUIRE(AnnotationMap.GetAnnotation(Key) == ValueA);
			});
		});

		REQUIRE(AnnotationMap.GetAnnotation(Key2) == ValueB);
	}
}

struct FAnnotationObject
{
	UObject* Object = nullptr;

	FAnnotationObject() {}

	FAnnotationObject(UObject* InObject) : Object(InObject) {}

	bool IsDefault() { return !Object; }
};

template <> struct TIsPODType<FAnnotationObject> { enum { Value = true }; };

TEST_CASE("UObject.AnnotationMap")
{
	FUObjectAnnotationSparse<FAnnotationObject, false> AnnotationMap;

	UObject* Key = NewObject<UMyAutoRTFMTestObject>();

	AutoRTFM::Testing::Commit([&]
	{
		UObject* Value = NewObject<UMyAutoRTFMTestObject>();
		AnnotationMap.GetAnnotation(Key);
		AnnotationMap.AddAnnotation(Key, Value);
	});

	REQUIRE(!AnnotationMap.GetAnnotation(Key).IsDefault());
}

TEST_CASE("UObject.AtomicallySetFlags")
{
	UObject* const Object = NewObject<UMyAutoRTFMTestObject>();

	constexpr EObjectFlags OldFlags = EObjectFlags::RF_Public | EObjectFlags::RF_Transient;
	constexpr EObjectFlags FlagsToAdd = EObjectFlags::RF_Transient | EObjectFlags::RF_NonPIEDuplicateTransient;

	// We need to ensure we cover the case where we are adding a flag that is already there
	// and thus cannot just wipe that out if we abort!
	Object->AtomicallyClearFlags(FlagsToAdd);
	Object->AtomicallySetFlags(OldFlags);

	REQUIRE(Object->HasAllFlags(OldFlags) & !Object->HasAllFlags(FlagsToAdd));

	AutoRTFM::Testing::Abort([&]
	{
		Object->AtomicallySetFlags(FlagsToAdd);
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(Object->HasAllFlags(OldFlags) & !Object->HasAllFlags(FlagsToAdd));

	AutoRTFM::Testing::Commit([&]
	{
		Object->AtomicallySetFlags(FlagsToAdd);
	});

	REQUIRE(Object->HasAllFlags(OldFlags) & Object->HasAllFlags(FlagsToAdd));
}

TEST_CASE("UObject.AtomicallyClearFlags")
{
	UObject* const Object = NewObject<UMyAutoRTFMTestObject>();

	constexpr EObjectFlags OldFlags = EObjectFlags::RF_Public | EObjectFlags::RF_Transient;
	constexpr EObjectFlags FlagsToClear = EObjectFlags::RF_Transient | EObjectFlags::RF_NonPIEDuplicateTransient;

	// We need to ensure we cover the case where we are adding a flag that is already there
	// and thus cannot just wipe that out if we abort!
	Object->AtomicallyClearFlags(FlagsToClear);
	Object->AtomicallySetFlags(OldFlags);

	REQUIRE(Object->HasAllFlags(OldFlags) & !Object->HasAllFlags(FlagsToClear));

	AutoRTFM::Testing::Abort([&]
	{
		Object->AtomicallyClearFlags(FlagsToClear);
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(Object->HasAllFlags(OldFlags) & !Object->HasAllFlags(FlagsToClear));

	AutoRTFM::Testing::Commit([&]
	{
		Object->AtomicallyClearFlags(FlagsToClear);
	});

	REQUIRE(Object->HasAnyFlags(OldFlags) & !Object->HasAllFlags(FlagsToClear));
}

// Tests that constructing a UObject in both the open and closed doesn't result
// in a corrupt FUObjectThreadContext. See SOL-7131.
TEST_CASE("UObject.FUObjectThreadContext")
{
	AutoRTFM::TScopedGuard<UMyAutoRTFMTestObject::FConstructorCallback*> CallbackScope(UMyAutoRTFMTestObject::ConstructorCallback, nullptr);

	struct AUTORTFM_ENABLE Fns
	{
		static void CreateObjectWithCtor(UMyAutoRTFMTestObject::FConstructorCallback* Ctor)
		{
			AutoRTFM::Open([&] { UMyAutoRTFMTestObject::ConstructorCallback = Ctor; });
			NewObject<UMyAutoRTFMTestObject>();
		}
		
		static void CtorCreateInnerClosed(const FObjectInitializer& ObjectInitializer, UMyAutoRTFMTestObject& Object)
		{
			AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([&]
			{
				REQUIRE(1 == FUObjectThreadContext::Get().IsInConstructor);
				CreateObjectWithCtor(nullptr);
				REQUIRE(1 == FUObjectThreadContext::Get().IsInConstructor);
			});
			REQUIRE(AutoRTFM::ETransactionStatus::Executing == Status);
		}
		
		static void CtorCreateInnerTransact(const FObjectInitializer& ObjectInitializer, UMyAutoRTFMTestObject& Object)
		{
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(1 == FUObjectThreadContext::Get().IsInConstructor);
				CreateObjectWithCtor(nullptr);
				REQUIRE(1 == FUObjectThreadContext::Get().IsInConstructor);
			});
		}

		static void CtorAbort(const FObjectInitializer& ObjectInitializer, UMyAutoRTFMTestObject& Object)
		{
			REQUIRE(1 == FUObjectThreadContext::Get().IsInConstructor);
			AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([&]
			{
				AutoRTFM::AbortTransaction();
				FAIL(/* unreachable */);
			});
			REQUIRE(AutoRTFM::ETransactionStatus::AbortedByRequest == Status);
		}
	};

	SECTION("Transact(UObjectCtor(Abort))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AutoRTFM::IsClosed());
			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);

			Fns::CreateObjectWithCtor(Fns::CtorAbort);
			FAIL(/* unreachable */);
		});

		REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
	}
	SECTION("Transact(UObjectCtor(), Abort)")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AutoRTFM::IsClosed());
			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
				
			NewObject<UMyAutoRTFMTestObject>();

			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);

			AutoRTFM::AbortTransaction();
			FAIL(/* unreachable */);
		});

		REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
	}

	SECTION("Transact(Open(UObjectCtor(Transact(UObjectCtor))), UObjectCtor(Abort))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AutoRTFM::IsClosed());
			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
				
			AutoRTFM::Open([&]
			{
				Fns::CreateObjectWithCtor(Fns::CtorCreateInnerTransact);
			});

			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);

			Fns::CreateObjectWithCtor(Fns::CtorAbort);
			FAIL(/* unreachable */);
		});

		REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
	}

	SECTION("Transact(Open(UObjectCtor(Transact(UObjectCtor))), Abort)")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AutoRTFM::IsClosed());
			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
				
			AutoRTFM::Open([&]
			{
				Fns::CreateObjectWithCtor(Fns::CtorCreateInnerTransact);
			});

			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);

			AutoRTFM::AbortTransaction();
			FAIL(/* unreachable */);
		});

		REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
	}

	SECTION("Transact(Open(UObjectCtor(Close(UObjectCtor))), UObjectCtor(Abort))")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AutoRTFM::IsClosed());
			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
				
			AutoRTFM::Open([&]
			{
				Fns::CreateObjectWithCtor(Fns::CtorCreateInnerClosed);
			});

			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);

			Fns::CreateObjectWithCtor(Fns::CtorAbort);
			FAIL(/* unreachable */);
		});

		REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
	}
	
	SECTION("Transact(Open(UObjectCtor(Close(UObjectCtor))), Abort)")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(AutoRTFM::IsClosed());
			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
				
			AutoRTFM::Open([&]
			{
				Fns::CreateObjectWithCtor(Fns::CtorCreateInnerClosed);
			});

			REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);

			AutoRTFM::AbortTransaction();
			FAIL(/* unreachable */);
		});

		REQUIRE(0 == FUObjectThreadContext::Get().IsInConstructor);
	}
}

TEST_CASE("UObject.AddRef")
{
	SECTION("Default")
	{
		UMyAutoRTFMTestObject* Object = NewObject<UMyAutoRTFMTestObject>();

		AutoRTFM::Testing::Commit([&]
		{
			Object->AddRef();
		});

		Object->ReleaseRef();
	}
}

TEST_CASE("UObject.ReleaseRef")
{
	SECTION("Default")
	{
		UMyAutoRTFMTestObject* Object = NewObject<UMyAutoRTFMTestObject>();

		Object->AddRef();

		AutoRTFM::Testing::Commit([&]
		{
			Object->ReleaseRef();
		});
	}

	SECTION("With Cascading Retry")
	{
		UMyAutoRTFMTestObject* Object = NewObject<UMyAutoRTFMTestObject>();

		Object->AddRef();

		bool bFirst = true;

		AutoRTFM::Testing::Commit([&]
		{
			Object->ReleaseRef();

			if (bFirst)
			{
				AutoRTFM::OnRetry([&] 
				{ 
					bFirst = false; 
				});
				AutoRTFM::CascadingRetryTransaction();
			}
		});
	}
}

TEST_CASE("TObjectPtr")
{
	UMyAutoRTFMTestObject* Object = NewObject<UMyAutoRTFMTestObject>();

	SECTION("Construct")
	{
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				TObjectPtr<UMyAutoRTFMTestObject> ObjectPtr(Object);
			});
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				TObjectPtr<UMyAutoRTFMTestObject> ObjectPtr(Object);
				AutoRTFM::AbortTransaction();
			});
		}
	}

	SECTION("Destruct")
	{
		std::optional<TObjectPtr<UMyAutoRTFMTestObject>> ObjectPtr = TObjectPtr<UMyAutoRTFMTestObject>(Object);
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				ObjectPtr.reset();
			});
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				ObjectPtr.reset();
				AutoRTFM::AbortTransaction();
			});
		}
	}
}

TEST_CASE("FGCObject")
{
	struct AUTORTFM_ENABLE FMyGCObject : FGCObject
	{
		bool bAlive = true;

		~FMyGCObject()
		{
			REQUIRE(bAlive);
			bAlive = false;
		}

		void AddReferencedObjects([[maybe_unused]] FReferenceCollector& Collector) override
		{
			REQUIRE(bAlive);
		}

		FString GetReferencerName() const override
		{
			REQUIRE(bAlive);
			return {};
		}
	};

	auto Test = [&] AUTORTFM_ENABLE (AUTORTFM_IMPLICIT_ENABLE auto&& Callback)
	{
		SECTION("NonTransactional")
		{
			Callback();
		}

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Callback();
			});
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Callback();
				AutoRTFM::AbortTransaction();
			});
		}
	};

	// Tests for FGCObject that is allocated on the heap.
	SECTION("Heap")
	{
		SECTION("Transact(Construct, Destruct)")
		{
			Test([&]
			{
				TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			});
		}

		SECTION("Transact(Construct, Unregister, Register, Destruct)")
		{
			Test([&]
			{
				TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
				Object->UnregisterGCObject();
				Object->RegisterGCObject();
			});
		}

		SECTION("Transact(Construct, Unregister, Destruct)")
		{
			Test([&]
			{
				TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
				Object->UnregisterGCObject();
			});
		}

		SECTION("Transact(Construct, Register, Destruct)")
		{
			Test([&]
			{
				TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
				Object->RegisterGCObject();
			});
		}

		SECTION("Transact(Construct, Register, Unregister, Destruct)")
		{
			Test([&]
			{
				TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
				Object->RegisterGCObject();
				Object->UnregisterGCObject();
			});
		}

		SECTION("Transact(Construct, Unregister, Unregister, Register, Register, Destruct)")
		{
			Test([&]
			{
				TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
				Object->UnregisterGCObject();
				Object->UnregisterGCObject();
				Object->RegisterGCObject();
				Object->RegisterGCObject();
			});
		}

		SECTION("Transact(Construct), Destruct")
		{
			TUniquePtr<FMyGCObject> Object;
			Test([&]
			{
				Object = MakeUnique<FMyGCObject>();
			});
		}

		SECTION("Construct, Transact(Destruct)")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object.Reset();
			});
		}

		SECTION("Construct, Transact(Unregister), Destruct")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
			});
		}

		SECTION("Construct, Transact(Unregister, Register), Destruct")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Object->RegisterGCObject();
			});
		}

		SECTION("Construct, Transact(Unregister, Destruct)")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Object.Reset();
			});
		}

		SECTION("Construct, Transact(Unregister, Register, Destruct)")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Object->RegisterGCObject();
				Object.Reset();
			});
		}

		SECTION("Construct, Transact(Unregister, Transact(Register)), Destruct")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Test([&]
				{
					Object->RegisterGCObject();
				});
			});
		}

		SECTION("Construct, Transact(Unregister, Register, Transact(Unregister)), Destruct")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Object->RegisterGCObject();
				Test([&]
				{
					Object->UnregisterGCObject();
				});
			});
		}

		SECTION("Construct, Transact(Unregister, Transact(Register), Destruct)")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Test([&]
				{
					Object->RegisterGCObject();
				});
				Object.Reset();
			});
		}

		SECTION("Construct, Transact(Unregister, Register, Transact(Unregister), Destruct)")
		{
			TUniquePtr<FMyGCObject> Object = MakeUnique<FMyGCObject>();
			Test([&]
			{
				Object->UnregisterGCObject();
				Object->RegisterGCObject();
				Test([&]
				{
					Object->UnregisterGCObject();
				});
				Object.Reset();
			});
		}
	}

	// Tests for FGCObject that is allocated within the transaction's stack.
	SECTION("Stack")
	{
		SECTION("Transact(Construct, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
			});
		}

		SECTION("Transact(Construct, Unregister, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				MyGCObject.UnregisterGCObject();
			});
		}

		SECTION("Transact(Construct, Unregister, Unregister, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				MyGCObject.UnregisterGCObject();
				MyGCObject.UnregisterGCObject();
				MyGCObject.RegisterGCObject();
			});
		}

		SECTION("Transact(Construct, Unregister, Register, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				MyGCObject.UnregisterGCObject();
				MyGCObject.RegisterGCObject();
			});
		}

		SECTION("Transact(Construct, Register, Register, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				MyGCObject.RegisterGCObject();
				MyGCObject.RegisterGCObject();
			});
		}

		SECTION("Transact(Construct, Register, Unregister, Register, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				MyGCObject.RegisterGCObject();
				MyGCObject.UnregisterGCObject();
				MyGCObject.RegisterGCObject();
			});
		}

		SECTION("Transact(Construct, Transact(Unregister, Register), Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				Test([&]
				{
					MyGCObject.UnregisterGCObject();
					MyGCObject.RegisterGCObject();
				});
			});
		}

		SECTION("Transact(Construct, Unregister, Transact(Register), Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				MyGCObject.UnregisterGCObject();
				Test([&]
				{
					MyGCObject.RegisterGCObject();
				});
			});
		}

		SECTION("Transact(Construct, Transact(Unregister), Register, Destruct)")
		{
			Test([&]
			{
				FMyGCObject MyGCObject;
				Test([&]
				{
					MyGCObject.UnregisterGCObject();
				});
				MyGCObject.RegisterGCObject();
			});
		}

		SECTION("Construct, Transact(Destruct)")
		{
			std::optional<FMyGCObject> MyGCObject{FMyGCObject{}};
			Test([&]
			{
				MyGCObject.reset();
			});
		}

		SECTION("Transact(Construct), Destruct")
		{
			std::optional<FMyGCObject> MyGCObject;
			Test([&]
			{
				MyGCObject = FMyGCObject{};
			});
		}

		SECTION("Construct, Transact(Unregister, Destruct)")
		{
			std::optional<FMyGCObject> MyGCObject{FMyGCObject{}};
			Test([&]
			{
				MyGCObject->UnregisterGCObject();
				MyGCObject.reset();
			});
		}

		SECTION("Transact(Construct, Unregister), Destruct")
		{
			std::optional<FMyGCObject> MyGCObject;
			Test([&]
			{
				MyGCObject = FMyGCObject{};
				MyGCObject->UnregisterGCObject();
			});
		}
	}
}

TEST_CASE("UObject.ObjectWithSubObject")
{
	UMyAutoRTFMTestObject* Outer = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObjectWithSubObjects* Object = nullptr;

	bool bRetry = true;

	AutoRTFM::Testing::Commit([&]
	{
		Object = NewObject<UMyAutoRTFMTestObjectWithSubObjects>(Outer, TEXT("WOWWEE"));
		REQUIRE(Object);
	});
}

#if ENABLE_STATNAMEDEVENTS_UOBJECT && !STATS
// Reconstructing an object in a transaction keeps the named event string of the old object if the transaction aborts.
// On commit the reconstructed object gets its own string and the old string is kept until the index is freed again.
TEST_CASE("UObject.ReconstructedObjectStatID")
{
	UMyAutoRTFMTestObject* const Outer = NewObject<UMyAutoRTFMTestObject>();
	UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>(Outer, TEXT("ReconstructedStatIDObject"));
	const TStatId OldStatID = Object->GetStatID(true);
	REQUIRE(OldStatID.IsValidStat());
	const FString OldStatName(OldStatID.GetName());
	const int32 NumRenamedObjects = GUObjectArray.GetNumRenamedObjectsWithStatIDStrings();

	SECTION("Commit")
	{
		UMyAutoRTFMTestObject* ReconstructedObject = nullptr;
		AutoRTFM::Testing::Commit([&]
		{
			ReconstructedObject = NewObject<UMyAutoRTFMTestObject>(Outer, TEXT("ReconstructedStatIDObject"));
		});

		REQUIRE(ReconstructedObject == Object);
		REQUIRE(GUObjectArray.GetNumRenamedObjectsWithStatIDStrings() == NumRenamedObjects + 1);
		REQUIRE(FString(OldStatID.GetName()) == OldStatName);

		const TStatId NewStatID = ReconstructedObject->GetStatID(true);
		REQUIRE(NewStatID.IsValidStat());
		REQUIRE(!(NewStatID == OldStatID));
		REQUIRE(FString(NewStatID.GetName()) == OldStatName);
	}

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			NewObject<UMyAutoRTFMTestObject>(Outer, TEXT("ReconstructedStatIDObject"));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Object->GetStatID(true) == OldStatID);
		REQUIRE(GUObjectArray.GetNumRenamedObjectsWithStatIDStrings() == NumRenamedObjects);
		REQUIRE(FString(OldStatID.GetName()) == OldStatName);
	}
}
#endif

// UpdateSuffixForNextNewObject() performs its update in the open, because both
// the critical section it takes and the annotation container it stores the
// suffix in are hazards in closed code. It therefore has to restore the suffix
// itself when a transaction that it was called from aborts.
TEST_CASE("UObject.UpdateSuffixForNextNewObject")
{
	// Catch2 re-runs this body for every section, so each section starts with a
	// parent that has no suffixes recorded against it yet.
	UObject* const Parent = NewObject<UMyAutoRTFMTestObject>();
	UClass* const Class = UMyAutoRTFMTestObject::StaticClass();

	// Advances the number suffix that UpdateSuffixForNextNewObject() records for
	// Parent and Class, returning the new suffix. This is the mutator that
	// MakeUniqueObjectName() uses to hand out the next unused name.
	auto IncrementSuffix = [] AUTORTFM_ENABLE (UObject* Parent, UClass* Class) -> int32
	{
		return UpdateSuffixForNextNewObject(Parent, Class, [](int32& Index) { ++Index; });
	};

	// Returns the number suffix currently recorded for Parent and Class without changing it.
	auto PeekSuffix = [] AUTORTFM_ENABLE (UObject* Parent, UClass* Class) -> int32
	{
		return UpdateSuffixForNextNewObject(Parent, Class, [](int32&) {});
	};

	SECTION("Increment, Increment, Peek")
	{
		REQUIRE(1 == IncrementSuffix(Parent, Class));
		REQUIRE(2 == IncrementSuffix(Parent, Class));
		REQUIRE(2 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(Increment, Increment), Peek")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(1 == IncrementSuffix(Parent, Class));
			REQUIRE(2 == IncrementSuffix(Parent, Class));
		});

		REQUIRE(2 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(Increment, Abort), Peek, Increment")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(1 == IncrementSuffix(Parent, Class));
			AutoRTFM::AbortTransaction();
		});

		// No suffix was recorded before the transaction, so the abort takes it
		// back to being unset and suffix 1 is handed out a second time.
		REQUIRE(0 == PeekSuffix(Parent, Class));
		REQUIRE(1 == IncrementSuffix(Parent, Class));
	}

	SECTION("Increment, Increment, Transact(Increment, Abort), Peek, Increment")
	{
		REQUIRE(1 == IncrementSuffix(Parent, Class));
		REQUIRE(2 == IncrementSuffix(Parent, Class));

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(3 == IncrementSuffix(Parent, Class));
			AutoRTFM::AbortTransaction();
		});

		// The abort restores the suffix the transaction started with.
		REQUIRE(2 == PeekSuffix(Parent, Class));
		REQUIRE(3 == IncrementSuffix(Parent, Class));
	}

	SECTION("Increment, Transact(Increment, Increment, Increment, Abort), Peek")
	{
		REQUIRE(1 == IncrementSuffix(Parent, Class));

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(2 == IncrementSuffix(Parent, Class));
			REQUIRE(3 == IncrementSuffix(Parent, Class));
			REQUIRE(4 == IncrementSuffix(Parent, Class));
			AutoRTFM::AbortTransaction();
		});

		// Every update the transaction made is unwound, not just the last one.
		REQUIRE(1 == PeekSuffix(Parent, Class));
	}

	SECTION("Increment, Transact(Assign, Abort), Peek")
	{
		REQUIRE(1 == IncrementSuffix(Parent, Class));

		AutoRTFM::Testing::Abort([&]
		{
			// RecycleUniqueObjectSuffixAnnotation() and UChildActorComponent
			// assign the suffix rather than incrementing it.
			REQUIRE(100 == UpdateSuffixForNextNewObject(Parent, Class, [](int32& Index) { Index = 100; }));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(1 == PeekSuffix(Parent, Class));
	}

	SECTION("Increment, Transact(Increment, Increment(OtherClass), Abort), Peek, Peek(OtherClass)")
	{
		UClass* const OtherClass = UMyAutoRTFMTestObjectWithSubObjects::StaticClass();

		REQUIRE(1 == IncrementSuffix(Parent, Class));

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(2 == IncrementSuffix(Parent, Class));
			REQUIRE(1 == IncrementSuffix(Parent, OtherClass));
			AutoRTFM::AbortTransaction();
		});

		// Each class has its own suffix under the parent, so one is restored to
		// the value it had and the other goes back to being unset.
		REQUIRE(1 == PeekSuffix(Parent, Class));
		REQUIRE(0 == PeekSuffix(Parent, OtherClass));
	}

	SECTION("Transact(Open(Increment), Abort), Peek")
	{
		// Callers that are already in the open, such as MakeUniqueObjectName(),
		// keep the suffix they were handed even if the transaction aborts.
		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::Open([&]
			{
				REQUIRE(1 == IncrementSuffix(Parent, Class));
			});

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(1 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(Increment, Open(Increment), Abort), Peek")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(1 == IncrementSuffix(Parent, Class));

			// Restoring the closed update would hand suffix 2 out a second
			// time, so the suffix has to be left as it is.
			AutoRTFM::Open([&]
			{
				REQUIRE(2 == IncrementSuffix(Parent, Class));
			});

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(2 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(Increment, Transact(Increment, Abort), Increment), Peek")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(1 == IncrementSuffix(Parent, Class));

			AutoRTFM::Testing::Abort([&]
			{
				REQUIRE(2 == IncrementSuffix(Parent, Class));
				AutoRTFM::AbortTransaction();
			});

			// The nested abort gave suffix 2 back, so it is handed out again.
			REQUIRE(2 == IncrementSuffix(Parent, Class));
		});

		REQUIRE(2 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(Transact(Increment), Abort), Peek")
	{
		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(1 == IncrementSuffix(Parent, Class));
			});

			AutoRTFM::AbortTransaction();
		});

		// Committing the nested transaction hands the restore to the outer one,
		// which then unwinds it.
		REQUIRE(0 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(Increment, Retry, Increment), Peek")
	{
		int32 FirstSuffix = 0;
		int32 SecondSuffix = 0;
		bool bRetried = false;

		AutoRTFM::Testing::Commit([&]
		{
			const int32 Suffix = IncrementSuffix(Parent, Class);

			if (bRetried)
			{
				SecondSuffix = Suffix;
			}
			else
			{
				AutoRTFM::OnRetry([&FirstSuffix, &bRetried, Suffix]
				{
					FirstSuffix = Suffix;
					bRetried = true;
				});

				AutoRTFM::CascadingRetryTransaction();
			}
		});

		REQUIRE(1 == FirstSuffix);
		REQUIRE(FirstSuffix == SecondSuffix);
		REQUIRE(1 == PeekSuffix(Parent, Class));
	}

	SECTION("Transact(NewObject(InnerParent), Increment(InnerParent), Abort)")
	{
		// The restore runs after the construction of InnerParent has been rolled
		// back, so it must still be able to reach the suffix annotation.
		AutoRTFM::Testing::Abort([&]
		{
			UObject* const InnerParent = NewObject<UMyAutoRTFMTestObject>();
			REQUIRE(1 == IncrementSuffix(InnerParent, Class));
			AutoRTFM::AbortTransaction();
		});
	}
}

TEST_CASE("UObject.FUniversallyUniqueObjectNameGenerator")
{
	SECTION("Constructed outside of transaction")
	{
		FGuid Seed;
		FUniversallyUniqueObjectNameGenerator Generator(Seed);

		const uint32 Value = Generator.GetNewValue();

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Generator.GetNewValue() != Value);
		});
	}

	SECTION("Constructed inside of transaction")
	{
		AutoRTFM::Testing::Commit([&]
		{
			FGuid Seed;
			FUniversallyUniqueObjectNameGenerator Generator(Seed);
			uint32 Value = Generator.GetNewValue();

			// Just check that we are definitely generating the pseudo-random values even in transactions.
			REQUIRE(Value != Generator.GetNewValue());
		});
	}

	SECTION("Seed is not reset by aborting transaction")
	{
		FGuid Seed;
		FUniversallyUniqueObjectNameGenerator Generator(Seed);

		uint32 Value = 0;

		AutoRTFM::Testing::Abort([&]
		{
			const uint32 TransactionalValue = Generator.GetNewValue();

			AutoRTFM::OnAbort([&Value, TransactionalValue]
			{
				Value = TransactionalValue;
			});

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Value != Generator.GetNewValue());
	}
}

// Test UObject creation with hash-table and annotation locks taken in opposite orders.
// Each nest holds these locks until it ends; contention must retry without deadlocking.
namespace
{
// Locks the object annotations, like the overridable-serialization queries that Verse makes.
void LookUpAnnotation(UObject* Object)
{
#if WITH_EDITORONLY_DATA
	FOverridableManager::Get().IsEnabled(Object);
#endif
}
} // namespace

TEST_CASE("UObject.NewObjectInTransactionsOnDifferentThreads")
{
	// Suppress retry logs during deliberate contention.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	constexpr int NumThreads = 4;
	constexpr int NumIterations = 100;
	constexpr int NumObjectsPerTransaction = 4;
	// Deadlocked if no iteration completes for this long. Contended retries make a loaded machine slow,
	// but never this slow between two iterations.
	constexpr std::chrono::seconds DeadlockTimeout{60};

#if WITH_EDITORONLY_DATA
	FOverridableManager::Create();
#endif
	UMyAutoRTFMTestObject* const Existing = NewObject<UMyAutoRTFMTestObject>();

	std::atomic<int> NumReady{0};
	std::atomic<int> NumCommitted{0};
	std::atomic<int> NumIterationsDone{0};
	std::atomic<int> NumFinished{0};

	std::vector<std::thread> Threads;
	Threads.reserve(NumThreads);
	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		// Alternate annotation and hash-table lock order.
		const bool bAnnotationFirst = (ThreadIndex % 2) == 0;
		Threads.emplace_back([&, bAnnotationFirst] AUTORTFM_OPEN
		{
			// Start together to force contention.
			NumReady.fetch_add(1, std::memory_order_release);
			while (NumReady.load(std::memory_order_acquire) < NumThreads)
			{
				std::this_thread::yield();
			}

			for (int Iteration = 0; Iteration < NumIterations; ++Iteration)
			{
				// Hold off GC so worker threads can set UObject root flags, as Verse does.
				FGCScopeGuard GCGuard;

				const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					if (bAnnotationFirst)
					{
						LookUpAnnotation(Existing);
					}
					else
					{
						TArray<UObject*> Objects;
						GetObjectsWithOuter(Existing, Objects);
					}
					UMyAutoRTFMTestObject* Outer = NewObject<UMyAutoRTFMTestObject>();
					for (int Index = 1; Index < NumObjectsPerTransaction; ++Index)
					{
						NewObject<UMyAutoRTFMTestObject>(Outer);
					}
				});
				if (Result == AutoRTFM::ETransactionResult::Committed)
				{
					NumCommitted.fetch_add(1, std::memory_order_relaxed);
				}
				NumIterationsDone.fetch_add(1, std::memory_order_relaxed);
			}
			NumFinished.fetch_add(1, std::memory_order_release);
		});
	}

	int LastIterationsDone = -1;
	auto LastProgress = std::chrono::steady_clock::now();
	while (NumFinished.load(std::memory_order_acquire) < NumThreads)
	{
		const int IterationsDone = NumIterationsDone.load(std::memory_order_relaxed);
		const auto Now = std::chrono::steady_clock::now();
		if (IterationsDone != LastIterationsDone)
		{
			LastIterationsDone = IterationsDone;
			LastProgress = Now;
		}
		else if (Now - LastProgress > DeadlockTimeout)
		{
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Threads still running reference this frame, so it can be neither joined nor unwound. Exit without
	// running the crash handler, which walks the stuck threads' stacks and can hang on them.
	if (NumFinished.load() != NumThreads)
	{
		CATCH_FAIL_CHECK("Deadlocked: no iteration completed in " << DeadlockTimeout.count() << "s ("
			<< NumIterationsDone.load() << " of " << NumThreads * NumIterations << " done)");
		std::cout.flush();
		std::fflush(nullptr);
		std::_Exit(EXIT_FAILURE);
	}

	for (std::thread& Thread : Threads)
	{
		Thread.join();
	}

	REQUIRE(NumCommitted.load() == NumThreads * NumIterations);
}
