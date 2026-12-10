// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassGameplayDebugTypes.h"
#include "MassCommonTypes.h"
#include "MassCommonFragments.h"
#include "Mass/EntityManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassGameplayDebugTypes)
#if WITH_MASSGAMEPLAY_DEBUG
#include "Mass/Debugger.h"


namespace UE::Mass::Debug
{

void GetDebugEntitiesAndLocations(const FMassEntityManager& EntityManager, TArray<FMassEntityHandle>& OutEntities, TArray<FVector>& OutLocations)
{
	int32 DebugEntityBegin, DebugEntityEnd;
	if (GetDebugEntitiesRange(DebugEntityBegin, DebugEntityEnd) == false)
	{
		return;
	}

	// the console sets the range freely, so it is clamped to the indices the storage holds
	// LastIndex < INT_MAX keeps the inclusive loop from overflowing
	// nothing is reserved up front: a wide range can name many more indices than it holds live entities
	const int32 FirstIndex = FMath::Max(DebugEntityBegin, 0);
	const int32 LastIndex = FMath::Min(DebugEntityEnd, EntityManager.DebugGetEntityStorageInterface().Num() - 1);

	for (int32 EntityIndex = FirstIndex; EntityIndex <= LastIndex; ++EntityIndex)
	{
		const FMassEntityHandle EntityHandle = ConvertEntityIndexToHandle(EntityManager, EntityIndex);
		if (EntityHandle.IsSet())
		{
			if (const FTransformFragment* TransformFragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(EntityHandle))
			{
				OutEntities.Add(EntityHandle);
				OutLocations.Add(TransformFragment->GetTransform().GetLocation());
			}
		}
	}
}

FMassEntityHandle ConvertEntityIndexToHandle(const FMassEntityManager& EntityManager, const int32 EntityIndex)
{
	return EntityManager.CreateEntityIndexHandle(EntityIndex);
}

} // namespace UE::Mass::Debug
#endif // WITH_MASSGAMEPLAY_DEBUG
