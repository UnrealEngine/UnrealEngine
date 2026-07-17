// Copyright Epic Games, Inc. All Rights Reserved.
#include "StructUtils/SharedStruct.h"
#include "UObject/GarbageCollectionInternalFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SharedStruct)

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
