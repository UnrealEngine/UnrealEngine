// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassObserverRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassObserverRegistry)

//----------------------------------------------------------------------//
// UMassObserverRegistry
//----------------------------------------------------------------------//
UMassObserverRegistry::UMassObserverRegistry()
{
	// there can be only one!
	check(HasAnyFlags(RF_ClassDefaultObject));
}

void UMassObserverRegistry::RegisterObserver(const UScriptStruct& ObservedType, const EMassObservedOperation Operation, TSubclassOf<UMassProcessor> ObserverClass)
{
	check(ObserverClass);
	const bool bIsFragment = UE::Mass::IsA<FMassFragment>(&ObservedType);
	checkSlow(bIsFragment || UE::Mass::IsA<FMassTag>(&ObservedType));

	// Observers might register later than the GC disregard window, causing a GC mismatch between this early-initialized class and them.
	const bool bIsDisregardForGC = GUObjectArray.IsDisregardForGC(this);
	if (bIsDisregardForGC && !(GUObjectArray.IsDisregardForGC(&ObservedType) || ObservedType.HasAnyFlags(RF_MarkAsRootSet)))
	{
		const_cast<UScriptStruct&>(ObservedType).AddToRoot();
	}

	if (bIsFragment)
	{
		(*FragmentObservers[(uint8)Operation]).FindOrAdd(&ObservedType).ClassCollection.AddUnique(ObserverClass);
	}
	else
	{
		(*TagObservers[(uint8)Operation]).FindOrAdd(&ObservedType).ClassCollection.AddUnique(ObserverClass);
	}
}


