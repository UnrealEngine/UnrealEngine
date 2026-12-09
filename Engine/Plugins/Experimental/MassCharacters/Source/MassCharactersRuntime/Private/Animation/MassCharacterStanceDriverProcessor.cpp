// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/MassCharacterStanceDriverProcessor.h"

#include "Animation/MassCharacterFullBody.h"
#include "Animation/MassCharacterLocomotionFragments.h"
#include "Mass/ExecutionContext.h"
#include "MassCharacterTypes.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplateRegistry.h"
#include "MassMovementFragments.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"
#include "MassWorldUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterStanceDriverProcessor)

namespace UE::MassCharacters::Private
{
	/**
	 * Shared driver body: evaluate a stance, offer it to the slot, and record what that stance selected.
	 * Hysteresis is read and written per stance, so drivers need no ordering against each other.
	 */
	static void DriveStance(const FMassCharacterStanceAnimSet& AnimSet, const FMassCharacterLocomotionTuning& Tuning,
		const float Speed, const float DirectionAngle, const uint8 Priority, const uint8 StanceIndex,
		FMassCharacterLocomotionStateFragment& State, FMassCharacterFullBodyFragment& Slot,
		UE::MassCharacters::Locomotion::FStancePose& OutPose)
	{
		checkf(StanceIndex < MaxCharacterStances, TEXT("Stance %u has no hysteresis slot"), StanceIndex);

		OutPose = UE::MassCharacters::Locomotion::EvaluateStancePose(
			AnimSet, Tuning, Speed, DirectionAngle, State.LastSelectedSequenceIndex[StanceIndex]);

		if (UE::MassCharacters::FullBody::TryWrite(Slot, Priority, OutPose.Pose))
		{
			// This stance's own last selection. A higher priority driver can still take the slot afterwards.
			State.LastSelectedSequenceIndex[StanceIndex] = OutPose.Pose.SequenceIndex;
		}
	}
}

//----------------------------------------------------------------------//
// Baseline locomotion driver
//----------------------------------------------------------------------//

UMassCharacterLocomotionDriverProcessor::UMassCharacterLocomotionDriverProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterFullBodyDrivers;

	// Direction is measured against this frame's interpolated transform.
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::CharacterInterpolation);

	// Reads only fragments, no actor or UObject state.
	bRequiresGameThreadExecution = false;
}

void UMassCharacterLocomotionDriverProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterLocomotionStateFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassCharacterFullBodyFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassCharacterFacingFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddConstSharedRequirement<FMassCharacterLocomotionParameters>();
}

void UMassCharacterLocomotionDriverProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		using namespace UE::MassCharacters;
		using namespace UE::MassCharacters::Private;

		const FMassCharacterLocomotionParameters& Params =
			ChunkContext.GetConstSharedFragment<FMassCharacterLocomotionParameters>();

		const TConstArrayView<FMassVelocityFragment> VelocityList = ChunkContext.GetFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FTransformFragment> TransformList = ChunkContext.GetFragmentView<FTransformFragment>();
		const TArrayView<FMassCharacterLocomotionStateFragment> StateList =
			ChunkContext.GetMutableFragmentView<FMassCharacterLocomotionStateFragment>();
		const TArrayView<FMassCharacterFullBodyFragment> SlotList =
			ChunkContext.GetMutableFragmentView<FMassCharacterFullBodyFragment>();
		const TArrayView<FMassCharacterFacingFragment> FacingList =
			ChunkContext.GetMutableFragmentView<FMassCharacterFacingFragment>();

		const float DeltaTime = ChunkContext.GetDeltaTimeSeconds();
		const bool bAlignFacing = (Params.FacingAlignSpeed >= 0.0f);

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			float Speed = 0.0f;
			const float DirectionAngle = Locomotion::ComputeDirectionAngle(
				TransformList[EntityIt].GetTransform(), VelocityList[EntityIt].Value, Speed);

			Locomotion::FStancePose Pose;
			DriveStance(Params.StandAnimSet, Params.Tuning, Speed, DirectionAngle, FullBody::BaselinePriority,
				Locomotion::StandStanceIndex, StateList[EntityIt], SlotList[EntityIt], Pose);

			if (!bAlignFacing)
			{
				continue;
			}

			// Residual between the actual direction and the selected clip's facing, scaled down at low speed.
			const float Residual = Pose.bUsedDirectional
				? FRotator::NormalizeAxis(DirectionAngle - Pose.CenterAngle)
				: 0.0f;
			const float SpeedAlpha = (Params.FacingAlignMinSpeed > 0.0f)
				? FMath::Clamp(Speed / Params.FacingAlignMinSpeed, 0.0f, 1.0f)
				: 1.0f;

			FMassCharacterFacingFragment& Facing = FacingList[EntityIt];
			Facing.FacingAngle = Locomotion::StepFacingAngle(
				Facing.FacingAngle, Residual * SpeedAlpha, Params.FacingAlignSpeed, DeltaTime);
		}
	});
}

//----------------------------------------------------------------------//
// Crouch stance driver
//----------------------------------------------------------------------//

UMassCharacterCrouchDriverProcessor::UMassCharacterCrouchDriverProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	// Stance drivers run in any order; the slot arbitrates by priority.
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterFullBodyDrivers;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::CharacterInterpolation);

	bRequiresGameThreadExecution = false;
}

void UMassCharacterCrouchDriverProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddTagRequirement<FMassCharacterCrouchStanceTag>(EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FMassCharacterStanceInputFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterLocomotionStateFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassCharacterFullBodyFragment>(EMassFragmentAccess::ReadWrite);

	EntityQuery.AddConstSharedRequirement<FMassCharacterCrouchLocomotionParameters>();
}

void UMassCharacterCrouchDriverProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		using namespace UE::MassCharacters;
		using namespace UE::MassCharacters::Private;

		const FMassCharacterCrouchLocomotionParameters& Params =
			ChunkContext.GetConstSharedFragment<FMassCharacterCrouchLocomotionParameters>();

		const TConstArrayView<FMassCharacterStanceInputFragment> StanceList =
			ChunkContext.GetFragmentView<FMassCharacterStanceInputFragment>();
		const TConstArrayView<FMassVelocityFragment> VelocityList = ChunkContext.GetFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FTransformFragment> TransformList = ChunkContext.GetFragmentView<FTransformFragment>();
		const TArrayView<FMassCharacterLocomotionStateFragment> StateList =
			ChunkContext.GetMutableFragmentView<FMassCharacterLocomotionStateFragment>();
		const TArrayView<FMassCharacterFullBodyFragment> SlotList =
			ChunkContext.GetMutableFragmentView<FMassCharacterFullBodyFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			if (StanceList[EntityIt].StanceIndex != Params.StanceIndex)
			{
				continue;
			}

			float Speed = 0.0f;
			const float DirectionAngle = Locomotion::ComputeDirectionAngle(
				TransformList[EntityIt].GetTransform(), VelocityList[EntityIt].Value, Speed);

			Locomotion::FStancePose Pose;
			DriveStance(Params.CrouchAnimSet, Params.Tuning, Speed, DirectionAngle, FullBody::MinDriverPriority,
				Params.StanceIndex, StateList[EntityIt], SlotList[EntityIt], Pose);
		}
	});
}

//----------------------------------------------------------------------//
// Traits
//----------------------------------------------------------------------//

void UMassCharacterLocomotionTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	FMassCharacterLocomotionParameters SharedParams;
	SharedParams.StandAnimSet = StandAnimSet;
	SharedParams.Tuning = Tuning;
	SharedParams.FacingAlignSpeed = FacingAlignSpeed;
	SharedParams.FacingAlignMinSpeed = FacingAlignMinSpeed;

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
	BuildContext.AddConstSharedFragment(EntityManager.GetOrCreateConstSharedFragment(SharedParams));

	// Server authored and replicated, so it exists on both sides for the schemas to match. The game writes it.
	BuildContext.AddFragment<FMassCharacterStanceInputFragment>();

	// Everything below is client side working state; a dedicated server evaluates no animation.
	if (!BuildContext.IsTargetNetMode(NM_DedicatedServer) || BuildContext.IsInspectingData())
	{
		BuildContext.AddFragment<FMassCharacterFullBodyFragment>();
		BuildContext.AddFragment<FMassCharacterFacingFragment>();
		BuildContext.AddFragment<FMassCharacterLocomotionStateFragment>();
		BuildContext.RequireFragment<FMassRepresentationAnimationFragment>();
		BuildContext.RequireFragment<FMassVelocityFragment>();
		BuildContext.RequireFragment<FTransformFragment>();
	}
}

bool UMassCharacterLocomotionTrait::ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext,
	const UWorld& World, FAdditionalTraitRequirements& OutTraitRequirements) const
{
	bool bValid = Super::ValidateTemplate(BuildContext, World, OutTraitRequirements);

	// Directional clips are optional, so only validate coverage once the config has opted into them.
	if (!StandAnimSet.DirectionalAnimations.IsEmpty())
	{
		bValid &= UE::MassCharacters::Locomotion::IsDirectionalCoverageComplete(
			StandAnimSet.DirectionalAnimations, TEXT("StandAnimSet.DirectionalAnimations"));
	}

	return bValid;
}

void UMassCharacterCrouchLocomotionTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	FMassCharacterCrouchLocomotionParameters SharedParams;
	SharedParams.CrouchAnimSet = CrouchAnimSet;
	SharedParams.Tuning = Tuning;
	SharedParams.StanceIndex = StanceIndex;

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
	BuildContext.AddConstSharedFragment(EntityManager.GetOrCreateConstSharedFragment(SharedParams));

	// The crouch driver's query gates on this tag. Added on both sides, since a tag is part of the archetype.
	BuildContext.AddTag<FMassCharacterCrouchStanceTag>();
}

bool UMassCharacterCrouchLocomotionTrait::ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext,
	const UWorld& World, FAdditionalTraitRequirements& OutTraitRequirements) const
{
	bool bValid = Super::ValidateTemplate(BuildContext, World, OutTraitRequirements);

	// This driver writes fragments the baseline trait owns.
	if (!BuildContext.HasConstSharedFragment<FMassCharacterLocomotionParameters>())
	{
		OutTraitRequirements.Add(FMassCharacterLocomotionParameters::StaticStruct());
		UE_LOGF(LogMassCharacters, Error,
			"UMassCharacterCrouchLocomotionTrait requires UMassCharacterLocomotionTrait on the same entity config.");
		bValid = false;
	}

	if (StanceIndex == UE::MassCharacters::Locomotion::StandStanceIndex || StanceIndex >= MaxCharacterStances)
	{
		UE_LOGF(LogMassCharacters, Error,
			"StanceIndex %u is out of range. It must be between 1 and %u.", StanceIndex, MaxCharacterStances - 1);
		bValid = false;
	}

	if (!CrouchAnimSet.DirectionalAnimations.IsEmpty())
	{
		bValid &= UE::MassCharacters::Locomotion::IsDirectionalCoverageComplete(
			CrouchAnimSet.DirectionalAnimations, TEXT("CrouchAnimSet.DirectionalAnimations"));
	}

	return bValid;
}
