// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/MassCharacterFacingSinkProcessor.h"

#include "Animation/MassCharacterLocomotionFragments.h"
#include "Animation/MassCharacterLocomotionSelection.h"
#include "Mass/ExecutionContext.h"
#include "MassCharacterActorAnimSyncProcessor.h"
#include "MassCharacterFragments.h"
#include "MassCharacterTypes.h"
#include "MassCommonFragments.h"
#include "MassRepresentationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterFacingSinkProcessor)

namespace UE::MassCharacters::Private
{
	/** Offsets smaller than this are not worth building a rotation for. */
	constexpr float FacingAngleWriteThreshold = 0.05f;
}

UMassCharacterFacingSinkProcessor::UMassCharacterFacingSinkProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterVisualization;

	// The offset is added to the rotation interpolation produced this frame, so it has to land after it.
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::CharacterInterpolation);
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::CharacterFullBodyDrivers);
	ExecutionOrder.ExecuteBefore.Add(UMassCharacterActorAnimSyncProcessor::StaticClass()->GetFName());
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Representation);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::VisualizationProcessing);

	bRequiresGameThreadExecution = false;
}

void UMassCharacterFacingSinkProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassCharacterFacingFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterReplicatedTransformFragment>(EMassFragmentAccess::None);
	EntityQuery.AddRequirement<FMassCharacterSmoothInterpTransformFragment>(
		EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassCharacterBufferedInterpTransformFragment>(
		EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterFacingSinkProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		using namespace UE::MassCharacters::Private;

		const TConstArrayView<FMassCharacterFacingFragment> FacingList =
			ChunkContext.GetFragmentView<FMassCharacterFacingFragment>();
		const TConstArrayView<FMassCharacterSmoothInterpTransformFragment> SmoothInterpList =
			ChunkContext.GetFragmentView<FMassCharacterSmoothInterpTransformFragment>();
		const TConstArrayView<FMassCharacterBufferedInterpTransformFragment> BufferedInterpList =
			ChunkContext.GetFragmentView<FMassCharacterBufferedInterpTransformFragment>();
		const TArrayView<FTransformFragment> TransformList = ChunkContext.GetMutableFragmentView<FTransformFragment>();

		const bool bIsBuffered = !BufferedInterpList.IsEmpty();
		const bool bIsSmooth = !SmoothInterpList.IsEmpty();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			// Base rotation comes from the interpolation state, which is always offset free.
			FQuat BaseRotation = FQuat::Identity;
			if (bIsBuffered)
			{
				BaseRotation = BufferedInterpList[EntityIt].CurrentRotation;
			}
			else if (bIsSmooth)
			{
				BaseRotation = SmoothInterpList[EntityIt].CurrentInterpolatedTransform.GetRotation();
			}

			FTransform& Transform = TransformList[EntityIt].GetMutableTransform();
			const float Angle = FacingList[EntityIt].FacingAngle;

			if (FMath::IsNearlyZero(Angle, FacingAngleWriteThreshold))
			{
				Transform.SetRotation(BaseRotation);
				continue;
			}

			Transform.SetRotation(BaseRotation * UE::MassCharacters::Locomotion::MakeFacingRotation(Angle));
		}
	});
}
