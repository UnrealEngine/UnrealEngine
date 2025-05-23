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

	if (bIsFragment)
	{
		FragmentObserverMaps[static_cast<uint8>(Operation)].FindOrAdd(&ObservedType).AddUnique(FSoftClassPath(ObserverClass));
	}
	else
	{
		TagObserverMaps[static_cast<uint8>(Operation)].FindOrAdd(&ObservedType).AddUnique(FSoftClassPath(ObserverClass));
	}
}
