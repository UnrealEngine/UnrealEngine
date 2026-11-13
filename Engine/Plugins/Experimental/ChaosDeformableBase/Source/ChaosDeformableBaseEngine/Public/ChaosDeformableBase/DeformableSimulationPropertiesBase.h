// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "DeformableSimulationPropertiesBase.generated.h"

struct FManagedArrayCollection;

namespace Chaos::Softs
{
	class FCollectionPropertyConstFacade;
	class FCollectionPropertyFacade;
}

/**
 * Runtime simulation property collections and facades for one simulation model.
 * These get created per asset simulation model when the host component or clothing bridge is registered.
 */
USTRUCT()
struct FChaosDeformableSimulationPropertiesBase
{
	GENERATED_BODY()

	TArray<TSharedPtr<const FManagedArrayCollection>> PropertyCollections;
	TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>> CollectionPropertyFacades;
	TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>> AssetCollectionPropertyFacades;  // Read-only facades over the original asset values

	CHAOSDEFORMABLEBASEENGINE_API void Initialize(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections);
};
