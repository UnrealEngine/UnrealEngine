// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosSimulationConfigBase.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace Chaos
{
	FSimulationConfigBase::FSimulationConfigBase() = default;

	FSimulationConfigBase::~FSimulationConfigBase() = default;

	void FSimulationConfigBase::Initialize(const TArray<TSharedPtr<const FManagedArrayCollection>>& InPropertyCollections, bool bForceDirty, int32 LODIndex)
	{
		// The config always holds at least one collection so the clamped accessors never index an empty array
		const int32 NumLODs = FMath::Max(InPropertyCollections.Num(), 1);
		if (LODIndex != INDEX_NONE && !FMath::IsWithin(LODIndex, 0, NumLODs))
		{
			return;
		}

		// A change of LOD count resizes the config, so every LOD must then be initialized
		const bool bAllLODs = LODIndex == INDEX_NONE || Properties.Num() != NumLODs;
		PropertyCollections.SetNum(NumLODs);
		Properties.SetNum(NumLODs);

		const int32 StartIndex = bAllLODs ? 0 : LODIndex;
		const int32 EndIndex = bAllLODs ? NumLODs - 1 : LODIndex;

		for (int32 Index = StartIndex; Index <= EndIndex; ++Index)
		{
			TSharedPtr<FManagedArrayCollection>& PropertyCollection = PropertyCollections[Index];
			TUniquePtr<Softs::FCollectionPropertyMutableFacade>& Property = Properties[Index];
			bool bIsNew = false;
			if (!PropertyCollection || !Property)
			{
				PropertyCollection = MakeShared<FManagedArrayCollection>();
				Property = MakeUnique<Softs::FCollectionPropertyMutableFacade>(PropertyCollection);
				bIsNew = true;
			}
			if (InPropertyCollections.IsValidIndex(Index) && InPropertyCollections[Index])
			{
				// Only copy the changed collections, the copy carries over the source dirty flags for the constraints to pick up
				if (bForceDirty || bIsNew || Softs::FCollectionPropertyConstFacade(InPropertyCollections[Index]).IsDirty())
				{
					Property->Copy(*InPropertyCollections[Index]);
				}
			}
			else if (bForceDirty || bIsNew)
			{
				Property->DefineSchema();
			}
		}
	}

	Softs::FCollectionPropertyMutableFacade& FSimulationConfigBase::ResetToSingleLOD()
	{
		PropertyCollections.Reset(1);
		Properties.Reset(1);
		TSharedPtr<FManagedArrayCollection>& PropertyCollection = PropertyCollections.Add_GetRef(MakeShared<FManagedArrayCollection>());
		return *Properties.Add_GetRef(MakeUnique<Softs::FCollectionPropertyMutableFacade>(PropertyCollection));
	}

	int32 FSimulationConfigBase::ClampLODIndex(int32 LODIndex) const
	{
		if (!Properties.IsValidIndex(LODIndex))
		{
			ensureMsgf(LODIndex == INDEX_NONE, TEXT("LOD index %d out of range (%d LODs)"), LODIndex, Properties.Num());
			LODIndex = FMath::Clamp(LODIndex, 0, Properties.Num() - 1);
		}
		return LODIndex;
	}

	const Softs::FCollectionPropertyConstFacade& FSimulationConfigBase::GetProperties(int32 LODIndex) const
	{
		return *Properties[ClampLODIndex(LODIndex)];
	}

	Softs::FCollectionPropertyFacade& FSimulationConfigBase::GetProperties(int32 LODIndex)
	{
		return *Properties[ClampLODIndex(LODIndex)];
	}

	TSharedPtr<const FManagedArrayCollection> FSimulationConfigBase::GetPropertyCollection(int32 LODIndex) const
	{
		return PropertyCollections[ClampLODIndex(LODIndex)];
	}
}  // End namespace Chaos
