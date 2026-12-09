// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** Update the existing property values from the asset collections, when their LOD count still matches. */
	CHAOSDEFORMABLEBASEENGINE_API void UpdateProperties(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections);

	/** Clear the dirty flags of a LOD's properties once the simulation consumed them. */
	CHAOSDEFORMABLEBASEENGINE_API void ClearDirtyFlags(int32 LODIndex) const;
};
