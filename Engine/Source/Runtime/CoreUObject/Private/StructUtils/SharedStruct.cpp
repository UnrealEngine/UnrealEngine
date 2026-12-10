// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "StructUtils/SharedStruct.h"
#include "CoreGlobals.h"
#include "UObject/GarbageCollection.h"
#include "UObject/GarbageCollectionInternalFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SharedStruct)

///////////////////////////////////////////////////////////////// FStructSharedMemory /////////////////////////////////////////////////////////////////

// Emptiness is what makes every reflection-driven operation on a neutralized block a no-op. The block-fitting
// requirement (the sentinel-aligned pointer plus the sentinel's size staying within the block's original
// allocation) is compiler/platform-dependent, so it's verified per block in NeutralizeStructMemory instead.
static_assert(std::is_empty_v<FNeutralizedStructSentinel>, "FNeutralizedStructSentinel must remain empty, see FStructSharedMemory::NeutralizeStructMemory");

void FStructSharedMemory::NeutralizeStructMemory()
{
	// The function's whole purpose is a narrow teardown window: the payload destructor has to run while ScriptStruct
	// still describes a valid type. Calling it one step too late would be silent undefined behavior on a freed
	// UScriptStruct - even the IsNeutralized early-out below resolves the type pointer - so fail loudly before
	// touching it. IsValidLowLevelFast is the standard best-effort dangling diagnostic. An already-neutralized
	// block passes trivially, its type being the permanent sentinel.
	const UScriptStruct* CurrentType = ScriptStruct.Get();
	checkf(CurrentType && CurrentType->IsValidLowLevelFast()
		, TEXT("NeutralizeStructMemory requires the block's struct type to still be a valid object"));

	if (IsNeutralized())
	{
		return;
	}

	// The block is torn between the payload destruction and the retarget below, while GC reachability
	// (AddStructReferencedObjects) reads the type and memory. The game-thread restriction is what closes that
	// race: reachability slices suspend their work and join their workers before returning to the game thread,
	// so game-thread code can never overlap them. The guard below is deliberately redundant on this path
	// (FGCCSyncObject::LockAsync no-ops on the game thread) - it exists as damage control for an erroneous
	// off-thread caller in configs where the check compiles out, where it does block against a running GC.
	check(IsInGameThread());
	FGCScopeGuard GCGuard;

	uint8* Payload = GetMutableMemory();
	const int32 PayloadSize = ScriptStruct->GetStructureSize();

	const UScriptStruct* SentinelType = FNeutralizedStructSentinel::StaticStruct();
	// The block's allocation was sized for the original payload. Whatever size and alignment the compiler gave the
	// (empty) sentinel on this platform, the pointer GetMemory will compute through it, plus the sentinel's reported
	// size, must stay within that allocation.
	const uint8* SentinelPayload = Align(reinterpret_cast<const uint8*>(StructMemory), SentinelType->GetMinAlignment());
	checkf(SentinelPayload + SentinelType->GetStructureSize() <= Payload + PayloadSize
		, TEXT("FNeutralizedStructSentinel does not fit within this block's allocation on this platform"));

	ScriptStruct->DestroyStruct(Payload);

	// Nothing reads these bytes through the sentinel (its reflection ops are no-ops and value hashing is
	// pointer-based), but stragglers holding typed pointers obtained before the retarget - the very population
	// neutralization exists for - would otherwise read stale data with embedded dangling pointers. Zeroing turns
	// those reads into null-like values, from the start of the trailing memory through the end of the destroyed
	// payload, covering any pointer GetMemory can compute after the retarget.
	FMemory::Memzero(StructMemory, static_cast<SIZE_T>(Payload - StructMemory) + static_cast<SIZE_T>(PayloadSize));

	ScriptStruct = SentinelType;
}

namespace UE::StructUtils::Private
{
	void NeutralizeSharedStructMemory(const FSharedStruct& SharedStruct)
	{
		if (FStructSharedMemory* SharedMemory = SharedStruct.StructMemoryPtr.Get())
		{
			SharedMemory->NeutralizeStructMemory();
		}
	}

	void NeutralizeSharedStructMemory(const FConstSharedStruct& ConstSharedStruct)
	{
		if (const FStructSharedMemory* SharedMemory = ConstSharedStruct.StructMemoryPtr.Get())
		{
			const_cast<FStructSharedMemory*>(SharedMemory)->NeutralizeStructMemory();
		}
	}
}

///////////////////////////////////////////////////////////////// FConstSharedStruct /////////////////////////////////////////////////////////////////

bool FConstSharedStruct::Identical(const FConstSharedStruct* Other, uint32 PortFlags) const
{
	// Only empty or strictly identical is considered equal
	return Other != nullptr
		&& GetMemory() == Other->GetMemory()
		&& GetScriptStruct() == Other->GetScriptStruct();
}

void FConstSharedStruct::AddStructReferencedObjects(FReferenceCollector& Collector)
{
	if (!StructMemoryPtr)
	{
		return;
	}

	// Multiple FConstSharedStruct/FSharedStruct instances may share the same underlying FStructSharedMemory.
	// Prevent duplicate reachability batching across GC workers by only processing the first caller per GC pass.
	const TOptional<uint32> CurrentPassCounter = Collector.GetReachabilityPassCounter();
	if (CurrentPassCounter.IsSet() && !StructMemoryPtr->MarkReachableForGCPass(CurrentPassCounter.GetValue()))
	{
		return;
	}

	if (TObjectPtr<const UScriptStruct>* StructPtr = GetScriptStructPtr(); StructPtr && *StructPtr)
	{
		Collector.AddReferencedObject(*StructPtr);
		Collector.AddPropertyReferencesWithStructARO(*StructPtr, const_cast<uint8*>(GetMemory()));
	}
}

///////////////////////////////////////////////////////////////// FSharedStruct /////////////////////////////////////////////////////////////////

bool FSharedStruct::Identical(const FSharedStruct* Other, uint32 PortFlags) const
{
	// Only empty or strictly identical is considered equal
	return Other != nullptr 
		&& GetMemory() == Other->GetMemory() 
		&& GetScriptStruct() == Other->GetScriptStruct();
}

void FSharedStruct::AddStructReferencedObjects(FReferenceCollector& Collector) const
{
	if (!StructMemoryPtr)
	{
		return;
	}

	// Multiple FConstSharedStruct/FSharedStruct instances may share the same underlying FStructSharedMemory.
	// Prevent duplicate reachability batching across GC workers by only processing the first caller per GC pass.
	const TOptional<uint32> CurrentPassCounter = Collector.GetReachabilityPassCounter();
	if (CurrentPassCounter.IsSet() && !StructMemoryPtr->MarkReachableForGCPass(CurrentPassCounter.GetValue()))
	{
		return;
	}

	if (TObjectPtr<const UScriptStruct>* StructPtr = GetScriptStructPtr(); StructPtr && *StructPtr)
	{
		Collector.AddReferencedObject(*StructPtr);
		Collector.AddPropertyReferencesWithStructARO(*StructPtr, const_cast<uint8*>(GetMemory()));
	}
}
