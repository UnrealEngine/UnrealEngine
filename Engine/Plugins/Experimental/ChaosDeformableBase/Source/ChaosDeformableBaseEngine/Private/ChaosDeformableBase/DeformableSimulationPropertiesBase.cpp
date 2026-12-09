// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSimulationPropertiesBase.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSimulationPropertiesBase)

void FChaosDeformableSimulationPropertiesBase::Initialize(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections)
{
	using namespace ::Chaos::Softs;
	PropertyCollections.Reset(AssetPropertyCollections.Num());
	CollectionPropertyFacades.Reset(AssetPropertyCollections.Num());
	AssetCollectionPropertyFacades.Reset(AssetPropertyCollections.Num());
	for (const TSharedRef<const FManagedArrayCollection>& AssetPropertyCollection : AssetPropertyCollections)
	{
		TSharedPtr<FManagedArrayCollection> PropertyCollection = MakeShared<FManagedArrayCollection>();
		TSharedRef<FCollectionPropertyMutableFacade> CollectionPropertyMutableFacade = MakeShared<FCollectionPropertyMutableFacade>(PropertyCollection);
		CollectionPropertyMutableFacade->Copy(*AssetPropertyCollection);  // This only copies properties from the asset's collection (in case it also contains other groups)
		CollectionPropertyFacades.Emplace(StaticCastSharedRef<FCollectionPropertyFacade>(CollectionPropertyMutableFacade));  // Mutable facades conveniently inherit from non mutable ones
		PropertyCollections.Emplace(MoveTemp(PropertyCollection));
		AssetCollectionPropertyFacades.Emplace(MakeShared<FCollectionPropertyConstFacade>(AssetPropertyCollection));
	}
}

void FChaosDeformableSimulationPropertiesBase::UpdateProperties(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections)
{
	if (AssetPropertyCollections.Num() == PropertyCollections.Num())
	{
		check(CollectionPropertyFacades.Num() == AssetPropertyCollections.Num());
		check(AssetCollectionPropertyFacades.Num() == AssetPropertyCollections.Num());
		for (int32 LODIndex = 0; LODIndex < AssetPropertyCollections.Num(); ++LODIndex)
		{
			CollectionPropertyFacades[LODIndex]->UpdateProperties(AssetPropertyCollections[LODIndex].ToSharedPtr());
			AssetCollectionPropertyFacades[LODIndex] = MakeShared<::Chaos::Softs::FCollectionPropertyConstFacade>(AssetPropertyCollections[LODIndex]);
		}
	}
}

void FChaosDeformableSimulationPropertiesBase::ClearDirtyFlags(int32 LODIndex) const
{
	if (CollectionPropertyFacades.IsValidIndex(LODIndex) && CollectionPropertyFacades[LODIndex].IsValid())
	{
		CollectionPropertyFacades[LODIndex]->ClearDirtyFlags();
	}
}
