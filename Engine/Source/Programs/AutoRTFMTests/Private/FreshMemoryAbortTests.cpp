// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Writes to memory allocated in the current transaction must not be logged because undo runs
// before OnAbort and would clobber open-side changes that OnAbort handlers read. Non-inlined
// helpers keep the compiler from proving the destinations are fresh and eliding write logging.

#include "AutoRTFM.h"
#include "Catch2Includes.h"
#include "HAL/UnrealMemory.h"

#include <new>

namespace
{

void MakeExtraAllocations()
{
	void* Padding[64];
	for (void*& Allocation : Padding)
	{
		Allocation = FMemory::Malloc(32);
	}
	for (void* Allocation : Padding)
	{
		// Closed frees are deferred until commit, so these remain live until abort.
		FMemory::Free(Allocation);
	}
}

UE_AUTORTFM_FORCENOINLINE void ClosedStore(int* P, int Value)
{
	*P = Value;
}

struct FIntrusiveRefCount
{
	int RefCount;

	int Release()
	{
		return RefCount--;
	}

	void AddRef(int& ObservedByRelease)
	{
		AutoRTFM::Open([this]
		{
			++RefCount;
		});
		AutoRTFM::OnAbort([this, &ObservedByRelease]
		{
			ObservedByRelease = Release();
		});
	}
};

UE_AUTORTFM_FORCENOINLINE FIntrusiveRefCount* Construct(void* Storage)
{
	return new (Storage) FIntrusiveRefCount{1};
}

}  // namespace

TEST_CASE("FreshMemoryAbort.OpenWriteSurvivesUntilAbortHandler")
{
	bool bMakeExtraAllocations = false;
	SECTION("Control") {}
	SECTION("64 extra allocations") { bMakeExtraAllocations = true; }

	int BeforeAbort = -1;
	int ObservedByHandler = -1;
	const auto Result = AutoRTFM::Transact([&]
	{
		int* P = static_cast<int*>(FMemory::Malloc(sizeof(int)));
		AutoRTFM::Open([P]
		{
			new (P) int(10);
		});
		if (bMakeExtraAllocations)
		{
			MakeExtraAllocations();
		}
		ClosedStore(P, 1);
		AutoRTFM::Open([P, &BeforeAbort]
		{
			BeforeAbort = ++*P;
		});
		// Abort tasks run in reverse order, so this reads P before Malloc's free task.
		AutoRTFM::OnAbort([P, &ObservedByHandler]
		{
			ObservedByHandler = *P;
		});
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	REQUIRE(BeforeAbort == 2);
	REQUIRE(ObservedByHandler == 2);
}

TEST_CASE("FreshMemoryAbort.IntrusiveRefCount")
{
	bool bMakeExtraAllocations = false;
	SECTION("Control") {}
	SECTION("64 extra allocations") { bMakeExtraAllocations = true; }

	int BeforeAbort = -1;
	int ObservedByRelease = -1;
	const auto Result = AutoRTFM::Transact([&]
	{
		void* Storage = FMemory::Malloc(sizeof(FIntrusiveRefCount));
		AutoRTFM::Open([Storage]
		{
			// Seed a live object so even a restored count is initialized.
			new (Storage) FIntrusiveRefCount{10};
		});
		if (bMakeExtraAllocations)
		{
			MakeExtraAllocations();
		}
		auto* Counter = Construct(Storage);
		Counter->AddRef(ObservedByRelease);
		AutoRTFM::Open([Counter, &BeforeAbort]
		{
			BeforeAbort = Counter->RefCount;
		});
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	REQUIRE(BeforeAbort == 2);
	REQUIRE(ObservedByRelease == 2);
}
