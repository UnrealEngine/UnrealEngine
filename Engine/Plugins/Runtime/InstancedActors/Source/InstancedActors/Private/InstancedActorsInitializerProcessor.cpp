// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "InstancedActorsInitializerProcessor.h"

#include "InstancedActorsManager.h"
#include "InstancedActorsData.h"

#include "Algo/Count.h"
#include "MassCommonFragments.h"
#include "Mass/ExecutionContext.h"
#include "Mass/EntityQuery.h"
#include "MassActorSubsystem.h"
#include "MassSignalSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstancedActorsInitializerProcessor)


UInstancedActorsInitializerProcessor::UInstancedActorsInitializerProcessor()
	: EntityQuery(*this)
{
	bAutoRegisterWithProcessingPhases = false;
}

void UInstancedActorsInitializerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	ProcessorRequirements.AddSubsystemRequirement<UMassSignalSubsystem>(EMassFragmentAccess::ReadWrite);

	EntityQuery.AddRequirement<FMassActorInstanceFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FInstancedActorsFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassGuidFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

/**
* Initializes transform and GUID fragments. For the transform, we're going to apply the InstanceActor's parent transform (i.e.,
* the ActorInstanceManager transform). As for the GUID, we'll assign it to an incremental index, that grows each time a fragment
* is initialized.
*/
template<bool bApplyManagerTranslationOnly, bool bFilterInstanceTransforms>
void InitInstanceFragments(UInstancedActorsData* InstanceData, const int32 InstanceDataSlot, int32& NextInstanceIndex, const FVector& ManagerLocation
	, const FTransform& ManagerTransform, TConstArrayView<FTransform> InstanceTransforms, TConstArrayView<int32> InstanceIndices, FMassExecutionContext& Context, TArray<FMassEntityHandle>& InOutEntitiesToSignal)
{
	const int32 NumEntities = Context.GetNumEntities();
	InOutEntitiesToSignal.Reserve(InOutEntitiesToSignal.Num() + NumEntities);

	TArrayView<FMassActorInstanceFragment> MassActorInstanceFragments = Context.GetMutableFragmentView<FMassActorInstanceFragment>();
	TArrayView<FInstancedActorsFragment> InstancedActorFragments = Context.GetMutableFragmentView<FInstancedActorsFragment>();
	TArrayView<FTransformFragment> TransformFragments = Context.GetMutableFragmentView<FTransformFragment>();
	TArrayView<FMassGuidFragment> GuidFragments = Context.GetMutableFragmentView<FMassGuidFragment>();

	// Block copy instance transforms if we don't need to filter for invalidated transforms
	if constexpr (!bFilterInstanceTransforms)
	{
		check(NextInstanceIndex + NumEntities <= InstanceTransforms.Num());
		check(TransformFragments.GetTypeSize() == sizeof(FTransform));
		FMemory::Memcpy(TransformFragments.GetData(), &InstanceTransforms[NextInstanceIndex], NumEntities * TransformFragments.GetTypeSize());
	}

	AInstancedActorsManager& Manager = InstanceData->GetManagerChecked();
	for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
	{
		FMassActorInstanceFragment& MassActorInstanceFragment = MassActorInstanceFragments[EntityIt];
		FInstancedActorsFragment& InstancedActorFragment = InstancedActorFragments[EntityIt];
		FTransformFragment& TransformFragment = TransformFragments[EntityIt];
		const FMassEntityHandle EntityHandle(Context.GetEntity(EntityIt));
		InOutEntitiesToSignal.Add(EntityHandle);

		int32 InstanceIndex = NextInstanceIndex;
		if constexpr (bFilterInstanceTransforms)
		{
			if (!InstanceIndices.IsEmpty())
			{
				InstanceIndex = InstanceIndices[NextInstanceIndex];
			}
			else
			{
				// Skip invalidated (scale 0) instance transforms
				while (InstanceTransforms[NextInstanceIndex].GetScale3D().IsZero())
				{
					++NextInstanceIndex;
					check(InstanceTransforms.IsValidIndex(NextInstanceIndex));
				}

				InstanceIndex = NextInstanceIndex;
			}
			// Copy local space transform
			TransformFragment.GetMutableTransform() = InstanceTransforms[InstanceIndex];
		}

		InstancedActorFragment.InstanceIndex = FInstancedActorsInstanceIndex(InstanceIndex);
		InstanceData->Entities[InstanceIndex] = EntityHandle;

		check(InstanceDataSlot != INDEX_NONE);
		MassActorInstanceFragment.Handle = FActorInstanceHandle::MakeDehydratedActorHandle(Manager
			, FInstancedActorsInstanceIndex::BuildCompositeIndex(InstanceDataSlot, InstanceIndex));

		// @todo make GuidFragments required if we decide to go with deterministic entity naming/guid-ing
		if (GuidFragments.Num())
		{
			GuidFragments[EntityIt].Guid.D = InstanceIndex;
		}

		// Convert to world space
		if constexpr (bApplyManagerTranslationOnly)
		{
			TransformFragment.GetMutableTransform().AddToTranslation(ManagerLocation);
		}
		else
		{
			TransformFragment.GetMutableTransform() *= ManagerTransform;
		}

		++NextInstanceIndex;
	}
}

void UInstancedActorsInitializerProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (!ensureMsgf(Context.ValidateAuxDataType<FInstancedActorsMassSpawnData>(), TEXT("Execution context has invalid AuxData or it's not FInstancedActorsMassSpawnData. Entity transforms won't be initialized.")))
	{
		return;
	}

	FInstancedActorsMassSpawnData& AuxData = Context.GetMutableAuxData().GetMutable<FInstancedActorsMassSpawnData>();
	UInstancedActorsData* InstanceData = AuxData.InstanceData.Get();
	check(InstanceData);

	const TConstArrayView<int32> InstanceIndices = AuxData.InstanceIndices;
	const TConstArrayView<FTransform> InstanceTransforms = AuxData.InstanceTransforms;
	const int32 FirstInstanceIndex = AuxData.FirstInstanceIndex;
	const int32 ExpectedNumEntities = AuxData.NumEntities;
	check(FirstInstanceIndex >= 0 && FirstInstanceIndex < InstanceTransforms.Num());
	check(ExpectedNumEntities > 0 && ExpectedNumEntities <= InstanceTransforms.Num() - FirstInstanceIndex);
	check(InstanceIndices.IsEmpty() || InstanceIndices.Num() == ExpectedNumEntities);
	check(InstanceIndices.IsEmpty() || (InstanceIndices[0] >= FirstInstanceIndex && InstanceIndices.Last() < InstanceTransforms.Num()));
	check(InstanceTransforms.Num() <= InstanceData->Entities.Num());
	if (InstanceIndices.IsEmpty())
	{
		for (int32 Index = FirstInstanceIndex; Index < InstanceTransforms.Num(); ++Index)
		{
			checkSlow(!InstanceData->Entities[Index].IsValid());
		}
	}
	else
	{
		for (int32 Index : InstanceIndices)
		{
			checkSlow(!InstanceData->Entities[Index].IsValid());
		}
	}

	const AInstancedActorsManager& Manager = InstanceData->GetManagerChecked();
	const int32 InstanceDataSlot = Manager.GetAllInstanceData().Find(InstanceData);
	const FVector ManagerLocation = Manager.GetActorLocation();
	const FTransform& ManagerTransform = Manager.GetActorTransform();
	const bool bApplyManagerTranslationOnly = (Manager.GetActorQuat().IsIdentity() && Manager.GetActorScale().Equals(FVector::OneVector));
	const bool bFilterInstanceTransforms = !InstanceIndices.IsEmpty() || ExpectedNumEntities < InstanceTransforms.Num() - FirstInstanceIndex;
	
	int32 NumInitializedEntities = 0;
	int32 NextInstanceIndex = InstanceIndices.IsEmpty() ? FirstInstanceIndex : 0;

	TArray<FMassEntityHandle> EntitiesToSignal;

	EntityQuery.ForEachEntityChunk(Context, [InstanceData, InstanceDataSlot, &NumInitializedEntities, &NextInstanceIndex, &ManagerLocation, &ManagerTransform, InstanceTransforms, InstanceIndices, bApplyManagerTranslationOnly, bFilterInstanceTransforms, &EntitiesToSignal](FMassExecutionContext& Context)
	{
		if (bApplyManagerTranslationOnly)
		{
			if (bFilterInstanceTransforms)
			{
				InitInstanceFragments<true, true>(InstanceData, InstanceDataSlot, NextInstanceIndex, ManagerLocation, ManagerTransform, InstanceTransforms, InstanceIndices, Context, EntitiesToSignal);
			}
			else
			{
				InitInstanceFragments<true, false>(InstanceData, InstanceDataSlot, NextInstanceIndex, ManagerLocation, ManagerTransform, InstanceTransforms, InstanceIndices, Context, EntitiesToSignal);
			}
		}
		else
		{
			if (bFilterInstanceTransforms)
			{
				InitInstanceFragments<false, true>(InstanceData, InstanceDataSlot, NextInstanceIndex, ManagerLocation, ManagerTransform, InstanceTransforms, InstanceIndices, Context, EntitiesToSignal);
			}
			else
			{
				InitInstanceFragments<false, false>(InstanceData, InstanceDataSlot, NextInstanceIndex, ManagerLocation, ManagerTransform, InstanceTransforms, InstanceIndices, Context, EntitiesToSignal);
			}
		}

		NumInitializedEntities += Context.GetNumEntities();
	});

	checkf(NumInitializedEntities == ExpectedNumEntities
		, TEXT("UInstancedActorsInitializerProcessor expects to initialize the requested number of entities"));

	// Check the batch mappings before callbacks can remove instances
	if (InstanceIndices.IsEmpty())
	{
		checkSlow(Algo::CountIf(MakeArrayView(InstanceData->Entities).Slice(FirstInstanceIndex, InstanceTransforms.Num() - FirstInstanceIndex),
			[](const FMassEntityHandle& EntityHandle) { return EntityHandle.IsValid(); }) == ExpectedNumEntities);
	}
	else
	{
		checkSlow(Algo::CountIf(InstanceIndices, [InstanceData](int32 Index) { return InstanceData->Entities[Index].IsValid(); }) == ExpectedNumEntities);
	}

	// Signal all entities inside the consolidated list
	if (EntitiesToSignal.Num())
	{
		UMassSignalSubsystem& SignalSubsystem = Context.GetMutableSubsystemChecked<UMassSignalSubsystem>();
		SignalSubsystem.SignalEntities(UE::Mass::Signals::ActorInstanceHandleChanged, EntitiesToSignal);
	}
}
