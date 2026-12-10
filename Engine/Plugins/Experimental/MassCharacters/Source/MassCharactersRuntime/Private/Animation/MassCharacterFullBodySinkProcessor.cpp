// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/MassCharacterFullBodySinkProcessor.h"

#include "Animation/MassCharacterFullBody.h"
#include "Mass/ExecutionContext.h"
#include "MassCharacterActorAnimSyncProcessor.h"
#include "MassCharacterTypes.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterFullBodySinkProcessor)

UMassCharacterFullBodySinkProcessor::UMassCharacterFullBodySinkProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterVisualization;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::CharacterFullBodyDrivers);
	ExecutionOrder.ExecuteBefore.Add(UMassCharacterActorAnimSyncProcessor::StaticClass()->GetFName());
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Representation);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::VisualizationProcessing);

	// Copies one fragment to another, no actor or UObject state.
	bRequiresGameThreadExecution = false;
}

void UMassCharacterFullBodySinkProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassCharacterFullBodyFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationAnimationFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterFullBodySinkProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FMassCharacterFullBodyFragment> SlotList =
			ChunkContext.GetFragmentView<FMassCharacterFullBodyFragment>();
		const TArrayView<FMassRepresentationAnimationFragment> AnimList =
			ChunkContext.GetMutableFragmentView<FMassRepresentationAnimationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			// Posted every frame. An entity whose drivers all stood down holds the last pose that won, which
			// is what the baseline write is for.
			AnimList[EntityIt].AnimData = SlotList[EntityIt].AnimData;
		}
	});
}
