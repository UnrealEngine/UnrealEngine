// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterProcessors.h"

#include "GameFramework/Character.h"
#include "Iris/IrisConstants.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "MassActorSubsystem.h"
#include "MassCharacterAttachmentTypes.h"
#include "MassCharacterClientConfig.h"
#include "MassCharacterCVarRegistry.h"
#include "MassCharacterFragments.h"
#include "MassCharacterGridFilter.h"
#include "MassCharacterSubsystem.h"
#include "MassCommonFragments.h"
#include "Mass/EntityUtils.h"
#include "Mass/ExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNetProcessors.h"
#include "MassNetworkFragments.h"
#include "MassCharacterAnimationHandler.h"
#include "MassCharacterVisualizationHandler.h"
#include "MassCharacterSignificanceHandlers.h"
#include "MassRepresentationAnimationProcessor.h"
#include "MassRepresentationFragments.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "MassRepresentationProcessor.h"
#include "MassRepresentationSubsystem.h"
#include "MassUpdateSkinnedMeshProcessor.h"
#include "MassVisualizationComponent.h"

#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"

namespace UE::MassCharacters::Private
{
	// Drops the per-entity ISKM instances owned by Representation and AttachmentHandle from the representation
	// subsystem, and the attachment record. Safe to call when no instance is live; does nothing in that case.
	static void RemoveSkinnedMeshInstance(UMassRepresentationSubsystem& RepresentationSubsystem,
		FMassEntityHandle EntityHandle,
		const FMassRepresentationFragment& Representation,
		const FSkinnedMeshInstanceVisualizationDescHandle AttachmentHandle,
		float LODSignificance)
	{
		if (AttachmentHandle.IsValid())
		{
			if (UMassVisualizationComponent* const VisualizationComponent = RepresentationSubsystem.GetVisualizationComponent())
			{
				VisualizationComponent->ClearEntityAttachment(EntityHandle, AttachmentHandle);
			}
		}

		if (Representation.CurrentRepresentation != EMassRepresentationType::SkinnedMeshInstance
			|| !Representation.SkinnedMeshDescHandle.IsValid())
		{
			return;
		}

		FMassInstancedSkinnedMeshInfoArrayView SkinnedMeshInfos = RepresentationSubsystem.GetMutableInstancedSkinnedMeshInfos();
		for (const FSkinnedMeshInstanceVisualizationDescHandle Handle : { Representation.SkinnedMeshDescHandle, AttachmentHandle })
		{
			if (Handle.IsValid() && SkinnedMeshInfos.IsValidIndex(Handle.ToIndex()))
			{
				SkinnedMeshInfos[Handle.ToIndex()].RemoveInstance(EntityHandle, LODSignificance);
			}
		}
	}
}

UMassCharacterSmoothReplicationTransformProcessor::UMassCharacterSmoothReplicationTransformProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
	
	bAutoRegisterWithProcessingPhases = true;

	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterInterpolation;
}

void UMassCharacterSmoothReplicationTransformProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterReplicatedTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterSmoothInterpTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddConstSharedRequirement<FMassCharacterInterpolationParameters>();
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadOnly);
}

void UMassCharacterSmoothReplicationTransformProcessor::Execute(FMassEntityManager& InEntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
	{
		const UMassCharacterSubsystem* CharacterSubsystem = Context.GetSubsystem<UMassCharacterSubsystem>();
		if (!ensure(CharacterSubsystem))
		{
			return;
		}
		const TArrayView<FTransformFragment> TransformList = Context.GetMutableFragmentView<FTransformFragment>();
		const TConstArrayView<FMassVelocityFragment> VelocityList = Context.GetFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = Context.GetFragmentView<FMassNetworkIDFragment>();
		const TConstArrayView<FMassCharacterReplicatedTransformFragment> ReplicatedTransformList = Context.GetFragmentView<FMassCharacterReplicatedTransformFragment>();
		const TArrayView<FMassCharacterSmoothInterpTransformFragment> InterpolatedTransformList = Context.GetMutableFragmentView<FMassCharacterSmoothInterpTransformFragment>();
		const FMassCharacterInterpolationParameters& InterpolationParameters = Context.GetConstSharedFragment<FMassCharacterInterpolationParameters>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			FTransformFragment& TransformFragment = TransformList[EntityIt];
			const FMassVelocityFragment& VelocityFragment = VelocityList[EntityIt];
			const FMassNetworkIDFragment& NetIDFragment = NetIDList[EntityIt];
			const FMassCharacterReplicatedTransformFragment& ReplicatedTransformFragment = ReplicatedTransformList[EntityIt];
			FMassCharacterSmoothInterpTransformFragment& InterpolatedTransformFragment = InterpolatedTransformList[EntityIt];
			const FTransform& RawTransform = FTransform(FQuat::MakeFromEuler(FVector(0.f, 0.f, ReplicatedTransformFragment.ReplicatedYaw)), ReplicatedTransformFragment.ReplicatedLocation);
			FTransform& CurrentTransform = InterpolatedTransformFragment.CurrentInterpolatedTransform;

			// If this is the first time we're running for this entity, snap
			if (CurrentTransform.Equals(FTransform::Identity))
			{
				CurrentTransform = RawTransform;
				TransformFragment.GetMutableTransform() = RawTransform;
				continue;
			}

			// If there's a Pawn spawned for this entity, copy its transform
			if (CharacterSubsystem->IsPawnVisualizationEnabledForEntity(NetIDFragment.NetID))
			{
				const FTransform PawnTransform = CharacterSubsystem->GetSpawnedPawnTransformForEntity(NetIDFragment.NetID);
				CurrentTransform = PawnTransform;
				TransformFragment.GetMutableTransform() = PawnTransform;
				continue;
			}

			/*
			 * Character Movement Interpolation algorithm
			 * 1 - Maintain extrapolated location taking into account last received velocity
			 * 2 - Override extrapolated location when receiving new authoritative location
			 * 3 - Maintain exponential-interpolated location chasing current extrapolated location
			 * 4 - Maintain final visible location chasing interpolated location with up to 110% of last received non zero speed
			 * 5 - Interpolate rotation towards actual movement performed this frame
			 *
			 * TODO:
			 * - Handle Grounding/Jumping/Falling (will need to replicate IsGrounded state)
			 */

			// Update last move speed
			float MoveSpeedSquared = VelocityFragment.Value.SizeSquared2D();
			if (MoveSpeedSquared > 1.f && FMath::Abs(MoveSpeedSquared - FMath::Square(InterpolatedTransformFragment.LastMoveSpeed)) > 1.f)
			{
				InterpolatedTransformFragment.LastMoveSpeed = FMath::Sqrt(MoveSpeedSquared);
			}

			// Extrapolate movement over passed DeltaTimeSeconds
			InterpolatedTransformFragment.ExtrapolatedLocation += VelocityFragment.Value * Context.GetDeltaTimeSeconds();

			// Interpolate target location
			const float DistanceToTarget = FVector::Dist2D(InterpolatedTransformFragment.TargetInterpolatedLocation,
				InterpolatedTransformFragment.ExtrapolatedLocation);
			const float WeightedConvergenceSpeed = InterpolationParameters.ExtrapolatedPositionLerpSpeed * DistanceToTarget;

			if (WeightedConvergenceSpeed < InterpolatedTransformFragment.LastMoveSpeed)
			{
				InterpolatedTransformFragment.TargetInterpolatedLocation = FMath::VInterpConstantTo(
					InterpolatedTransformFragment.TargetInterpolatedLocation,
					InterpolatedTransformFragment.ExtrapolatedLocation,
					Context.GetDeltaTimeSeconds(), InterpolatedTransformFragment.LastMoveSpeed);

				// TODO: deceleration?
			}
			else
			{
				InterpolatedTransformFragment.TargetInterpolatedLocation = FMath::VInterpTo(
					InterpolatedTransformFragment.TargetInterpolatedLocation,
					InterpolatedTransformFragment.ExtrapolatedLocation,
					Context.GetDeltaTimeSeconds(), InterpolationParameters.ExtrapolatedPositionLerpSpeed);
			}

			// Move towards target location (chase from our own state, not FTransformFragment)
			FVector InterpolatedLocation = FMath::VInterpConstantTo(CurrentTransform.GetLocation(),
				InterpolatedTransformFragment.TargetInterpolatedLocation, Context.GetDeltaTimeSeconds(),
				InterpolationParameters.ChaseSpeedMultiplier * InterpolatedTransformFragment.LastMoveSpeed);

			// Calculate current velocity
			FVector FrameMovement = InterpolatedLocation - CurrentTransform.GetLocation();
			float DeltaTimeSeconds = Context.GetDeltaTimeSeconds();
			if (!FMath::IsNearlyZero(DeltaTimeSeconds))
			{
				InterpolatedTransformFragment.LocalVelocity = FrameMovement / DeltaTimeSeconds;
			}

			FQuat TargetLookRotation;
			bool bUpdateRotation = false;
			if (InterpolationParameters.bOrientTowardMovement)
			{
				FVector LocalVelocityXY = InterpolatedTransformFragment.LocalVelocity;
				LocalVelocityXY.Z = 0;
				if (LocalVelocityXY.SizeSquared2D() > 100)
				{
					bUpdateRotation = true;
					TargetLookRotation = FRotationMatrix::MakeFromXZ(LocalVelocityXY, FVector::UpVector).ToQuat();
				}
			}
			else
			{
				bUpdateRotation = true;
				TargetLookRotation = RawTransform.GetRotation();
			}
			if (bUpdateRotation)
			{
				CurrentTransform.SetRotation(FMath::QInterpTo(CurrentTransform.GetRotation(), TargetLookRotation,
					Context.GetDeltaTimeSeconds(), InterpolationParameters.RotationLerpSpeed));
			}

			// Update internal state and write out to FTransformFragment
			CurrentTransform.SetLocation(InterpolatedLocation);
			TransformFragment.GetMutableTransform() = CurrentTransform;
		}
	});
}

UMassCharacterServerTransformExtractProcessor::UMassCharacterServerTransformExtractProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server);

	bAutoRegisterWithProcessingPhases = true;

	// PrePhysics runs entirely before the PostPhysics MassIris sync that commits this fragment to the
	// wire. Run after SyncWorldToMass so FTransformFragment already reflects this frame's pawn motion.
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::SyncWorldToMass);
}

void UMassCharacterServerTransformExtractProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterReplicatedTransformFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterServerTransformExtractProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
	{
		const TConstArrayView<FTransformFragment> TransformList = Context.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FMassVelocityFragment> VelocityList = Context.GetFragmentView<FMassVelocityFragment>();
		const TArrayView<FMassCharacterReplicatedTransformFragment> ReplicatedTransformList =
			Context.GetMutableFragmentView<FMassCharacterReplicatedTransformFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FTransform& Transform = TransformList[EntityIt].GetTransform();
			FMassCharacterReplicatedTransformFragment& ReplicatedTransform = ReplicatedTransformList[EntityIt];

			// Location, yaw, and velocity are the wire payload; the client reconstructs interpolation state.
			ReplicatedTransform.ReplicatedLocation = Transform.GetLocation();
			ReplicatedTransform.ReplicatedYaw = Transform.GetRotation().Rotator().Yaw;
			ReplicatedTransform.ReplicatedVelocity = VelocityList[EntityIt].Value;
		}
	});
}

UMassCharacterBufferedInterpTransformProcessor::UMassCharacterBufferedInterpTransformProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);

	bAutoRegisterWithProcessingPhases = true;

	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterInterpolation;
}

void UMassCharacterBufferedInterpTransformProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassCharacterReplicatedTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassCharacterBufferedInterpTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddConstSharedRequirement<FMassCharacterBufferedInterpParameters>();
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadOnly);
}

void UMassCharacterBufferedInterpTransformProcessor::Execute(FMassEntityManager& InEntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
	{
		const UMassCharacterSubsystem* CharacterSubsystem = Context.GetSubsystem<UMassCharacterSubsystem>();
		if (!ensure(CharacterSubsystem))
		{
			return;
		}

		const TArrayView<FTransformFragment> TransformList = Context.GetMutableFragmentView<FTransformFragment>();
		const TConstArrayView<FMassCharacterReplicatedTransformFragment> ReplicatedTransformList = Context.GetFragmentView<FMassCharacterReplicatedTransformFragment>();
		const TArrayView<FMassVelocityFragment> VelocityList = Context.GetMutableFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = Context.GetFragmentView<FMassNetworkIDFragment>();
		const TArrayView<FMassCharacterBufferedInterpTransformFragment> BufferedInterpList = Context.GetMutableFragmentView<FMassCharacterBufferedInterpTransformFragment>();
		const FMassCharacterBufferedInterpParameters& Params = Context.GetConstSharedFragment<FMassCharacterBufferedInterpParameters>();

		const double CurrentWorldTime = Context.GetWorld()->GetTimeSeconds();
		const float DeltaTime = Context.GetDeltaTimeSeconds();
		const float BaseBufferDelay = FMath::Max(Params.BufferDelay, 0.01f);

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			FTransformFragment& TransformFragment = TransformList[EntityIt];
			const FMassCharacterReplicatedTransformFragment& ReplicatedTransform = ReplicatedTransformList[EntityIt];
			FMassVelocityFragment& VelocityFragment = VelocityList[EntityIt];
			const FMassNetworkIDFragment& NetIDFragment = NetIDList[EntityIt];
			FMassCharacterBufferedInterpTransformFragment& BufferedInterp = BufferedInterpList[EntityIt];

			FTransform& InterpolatedTransform = TransformFragment.GetMutableTransform();

			// 1. First-frame init: snap to replicated position and seed the buffer
			if (!BufferedInterp.bInitialized)
			{
				const FQuat InitRotation = FQuat::MakeFromEuler(FVector(0.f, 0.f, ReplicatedTransform.ReplicatedYaw));
				InterpolatedTransform = FTransform(InitRotation, ReplicatedTransform.ReplicatedLocation);
				BufferedInterp.CurrentRotation = InitRotation;
				BufferedInterp.LastProcessedReplicatedLocation = ReplicatedTransform.ReplicatedLocation;
				BufferedInterp.LastProcessedReplicatedYaw = ReplicatedTransform.ReplicatedYaw;
				BufferedInterp.LastProcessedReplicatedVelocity = ReplicatedTransform.ReplicatedVelocity;

				// Seed the buffer with the initial position so we don't stall on the next frame
				FReplicatedTransformSnapshot InitSnapshot;
				InitSnapshot.Location = ReplicatedTransform.ReplicatedLocation;
				InitSnapshot.Yaw = ReplicatedTransform.ReplicatedYaw;
				InitSnapshot.Velocity = ReplicatedTransform.ReplicatedVelocity;
				InitSnapshot.ReceiveTime = CurrentWorldTime;
				BufferedInterp.PushSnapshot(InitSnapshot);
				BufferedInterp.bInitialized = true;
				BufferedInterp.AdaptiveDelay = BaseBufferDelay;
				continue;
			}

			// 2. Pawn visualization handling.
			// When pawn viz is fully active, lock to the pawn transform and flush stale buffer data.
			// When a pawn exists but viz is not yet active (cosmetics loading), rapidly converge
			// toward the pawn so the ISM->Actor transition is seamless when viz flips on.
			const bool bPawnVizActive = CharacterSubsystem->IsPawnVisualizationEnabledForEntity(NetIDFragment.NetID);
			if (bPawnVizActive)
			{
				const FTransform PawnTransform = CharacterSubsystem->GetSpawnedPawnTransformForEntity(NetIDFragment.NetID);
				InterpolatedTransform = PawnTransform;
				BufferedInterp.CurrentRotation = PawnTransform.GetRotation();
				BufferedInterp.LastProcessedReplicatedLocation = ReplicatedTransform.ReplicatedLocation;
				BufferedInterp.LastProcessedReplicatedYaw = ReplicatedTransform.ReplicatedYaw;
				BufferedInterp.LastProcessedReplicatedVelocity = ReplicatedTransform.ReplicatedVelocity;

				// Seed the buffer with the pawn's current position so that when pawn viz
				// turns off, normal interpolation can resume immediately from here instead
				// of stalling while the buffer refills.
				BufferedInterp.FlushBuffer();
				FReplicatedTransformSnapshot PawnSnapshot;
				PawnSnapshot.Location = PawnTransform.GetLocation();
				PawnSnapshot.Yaw = PawnTransform.GetRotation().Rotator().Yaw;
				PawnSnapshot.Velocity = ReplicatedTransform.ReplicatedVelocity;
				PawnSnapshot.ReceiveTime = CurrentWorldTime;
				BufferedInterp.PushSnapshot(PawnSnapshot);
				continue;
			}

			const ACharacter* SpawnedPawn = CharacterSubsystem->GetPawnForEntity(NetIDFragment.NetID);
			if (SpawnedPawn != nullptr)
			{
				// Pawn exists but viz not ready yet. Rapidly converge the ISM position toward
				// the pawn so the handoff is smooth when cosmetics finish loading.
				const FTransform PawnTransform = CharacterSubsystem->GetSpawnedPawnTransformForEntity(NetIDFragment.NetID);

				// Guard: if the subsystem returned identity, the pawn is in a bad state.
				// Fall through to normal interpolation instead of converging toward origin.
				if (PawnTransform.Equals(FTransform::Identity))
				{
					// Still update last-processed so we don't stale-detect on normal path
					BufferedInterp.LastProcessedReplicatedLocation = ReplicatedTransform.ReplicatedLocation;
					BufferedInterp.LastProcessedReplicatedYaw = ReplicatedTransform.ReplicatedYaw;
					BufferedInterp.LastProcessedReplicatedVelocity = ReplicatedTransform.ReplicatedVelocity;
				}
				else
				{
					const FVector OldLocation = InterpolatedTransform.GetLocation();

					constexpr float ConvergenceSpeed = 15.f;
					const FVector ConvergedLocation = FMath::VInterpTo(
						OldLocation, PawnTransform.GetLocation(),
						DeltaTime, ConvergenceSpeed);
					const FQuat ConvergedRotation = FMath::QInterpTo(
						BufferedInterp.CurrentRotation, PawnTransform.GetRotation(),
						DeltaTime, ConvergenceSpeed);
					BufferedInterp.CurrentRotation = ConvergedRotation;

					InterpolatedTransform.SetLocation(ConvergedLocation);
					InterpolatedTransform.SetRotation(ConvergedRotation);

					if (!FMath::IsNearlyZero(DeltaTime))
					{
						BufferedInterp.LocalVelocity = (ConvergedLocation - OldLocation) / DeltaTime;
					}

					// Seed the buffer with the converged position so that if the pawn
					// despawns mid-convergence, normal interpolation resumes smoothly
					// from wherever we are rather than freezing.
					BufferedInterp.FlushBuffer();
					FReplicatedTransformSnapshot ConvergenceSnapshot;
					ConvergenceSnapshot.Location = ConvergedLocation;
					ConvergenceSnapshot.Yaw = ConvergedRotation.Rotator().Yaw;
					ConvergenceSnapshot.Velocity = ReplicatedTransform.ReplicatedVelocity;
					ConvergenceSnapshot.ReceiveTime = CurrentWorldTime;
					BufferedInterp.PushSnapshot(ConvergenceSnapshot);

					BufferedInterp.LastProcessedReplicatedLocation = ReplicatedTransform.ReplicatedLocation;
					BufferedInterp.LastProcessedReplicatedYaw = ReplicatedTransform.ReplicatedYaw;
					BufferedInterp.LastProcessedReplicatedVelocity = ReplicatedTransform.ReplicatedVelocity;
					continue;
				}
			}

			// 3. Compute render time (use per-entity adaptive delay if enabled)
			const float EffectiveBufferDelay = Params.bAdaptiveBufferDelay
				? FMath::Max(BufferedInterp.AdaptiveDelay, BaseBufferDelay)
				: BaseBufferDelay;
			const double RenderTime = CurrentWorldTime - EffectiveBufferDelay;

			// 4. Ingest new replication data (detect changes in location, yaw or velocity)
			const bool bLocationChanged = !ReplicatedTransform.ReplicatedLocation.Equals(
				BufferedInterp.LastProcessedReplicatedLocation, 0.01f);
			const bool bYawChanged = !FMath::IsNearlyEqual(
				ReplicatedTransform.ReplicatedYaw, BufferedInterp.LastProcessedReplicatedYaw, 0.1f);
			// A stop can arrive as a velocity change alone, with the position already settled.
			constexpr float VelocityChangeTolerance = 1.f;
			const bool bStoppedOrStarted =
				ReplicatedTransform.ReplicatedVelocity.IsZero() != BufferedInterp.LastProcessedReplicatedVelocity.IsZero();
			const bool bVelocityChanged = bStoppedOrStarted
				|| !ReplicatedTransform.ReplicatedVelocity.Equals(BufferedInterp.LastProcessedReplicatedVelocity, VelocityChangeTolerance);

			if (bLocationChanged || bYawChanged || bVelocityChanged)
			{
				// Teleport detection: if the position jumped too far, flush and snap
				bool bTeleported = false;
				if (bLocationChanged && FVector::DistSquared(
					ReplicatedTransform.ReplicatedLocation,
					BufferedInterp.LastProcessedReplicatedLocation) > FMassCharacterBufferedInterpTransformFragment::TeleportThresholdSq)
				{
					BufferedInterp.FlushBuffer();
					const FQuat TeleportRotation = FQuat::MakeFromEuler(FVector(0.f, 0.f, ReplicatedTransform.ReplicatedYaw));
					InterpolatedTransform.SetLocation(ReplicatedTransform.ReplicatedLocation);
					InterpolatedTransform.SetRotation(TeleportRotation);
					BufferedInterp.CurrentRotation = TeleportRotation;
					BufferedInterp.LocalVelocity = FVector::ZeroVector;
					bTeleported = true;
				}

				// Resuming after the buffer ran dry starts from what is on screen, so the change plays out over the buffer delay.
				const bool bBufferRanDry = BufferedInterp.SnapshotCount > 0
					&& RenderTime > BufferedInterp.GetSnapshot(BufferedInterp.SnapshotCount - 1).ReceiveTime;
				if (!bTeleported && bBufferRanDry)
				{
					FReplicatedTransformSnapshot DisplayedSnapshot;
					DisplayedSnapshot.Location = InterpolatedTransform.GetLocation();
					DisplayedSnapshot.Yaw = BufferedInterp.CurrentRotation.Rotator().Yaw;
					DisplayedSnapshot.Velocity = VelocityFragment.Value;
					DisplayedSnapshot.ReceiveTime = RenderTime;
					BufferedInterp.PushSnapshot(DisplayedSnapshot);
					BufferedInterp.bIsExtrapolating = false;
				}

				FReplicatedTransformSnapshot Snapshot;
				Snapshot.Location = ReplicatedTransform.ReplicatedLocation;
				Snapshot.Yaw = ReplicatedTransform.ReplicatedYaw;
				// Zero replicated velocity means the entity stopped.
				Snapshot.Velocity = bTeleported ? FVector::ZeroVector : ReplicatedTransform.ReplicatedVelocity;
				Snapshot.ReceiveTime = CurrentWorldTime;
				BufferedInterp.PushSnapshot(Snapshot, RenderTime);
				BufferedInterp.LastProcessedReplicatedLocation = ReplicatedTransform.ReplicatedLocation;
				BufferedInterp.LastProcessedReplicatedYaw = ReplicatedTransform.ReplicatedYaw;
				BufferedInterp.LastProcessedReplicatedVelocity = ReplicatedTransform.ReplicatedVelocity;
			}

			// 5. Sample the buffer
			if (BufferedInterp.SnapshotCount == 0)
			{
				continue;
			}

			const FVector OldLocation = InterpolatedTransform.GetLocation();
			FVector NewLocation = OldLocation;
			float SampledYaw = 0.f;
			FVector SampledVelocity = FVector::ZeroVector;

			const FReplicatedTransformSnapshot& Newest = BufferedInterp.GetSnapshot(BufferedInterp.SnapshotCount - 1);

			if (RenderTime > Newest.ReceiveTime)
			{
				// Past newest snapshot: extrapolate
				const double TimePastNewest = RenderTime - Newest.ReceiveTime;
				BufferedInterp.bIsExtrapolating = true;

				const double MaxExtrapolationTime = static_cast<double>(Params.MaxExtrapolationTime);
				const double ClampedTime = FMath::Min(TimePastNewest, MaxExtrapolationTime);
				NewLocation = Newest.Location + Newest.Velocity * ClampedTime;
				SampledYaw = Newest.Yaw;

				// The position holds once extrapolation is clamped, so the entity reads as stopped from then on.
				const bool bStillExtrapolating = TimePastNewest < MaxExtrapolationTime;
				SampledVelocity = bStillExtrapolating ? Newest.Velocity : FVector::ZeroVector;
			}
			else
			{
				FVector InterpolatedLocation;
				float InterpolatedYaw;
				BufferedInterp.SampleAtTime(RenderTime, InterpolatedLocation, InterpolatedYaw, SampledVelocity);

				if (BufferedInterp.bIsExtrapolating)
				{
					// Render time moved back behind the newest snapshot, which happens when the adaptive delay grows faster
					// than real time. Blend toward the interpolated pose to avoid a pop.
					constexpr float RecoverySpeed = 10.f;
					NewLocation = FMath::VInterpTo(OldLocation, InterpolatedLocation, DeltaTime, RecoverySpeed);
					const FQuat TargetRot = FQuat::MakeFromEuler(FVector(0.f, 0.f, InterpolatedYaw));
					SampledYaw = FMath::QInterpTo(BufferedInterp.CurrentRotation, TargetRot, DeltaTime, RecoverySpeed).Rotator().Yaw;
				}
				else
				{
					NewLocation = InterpolatedLocation;
					SampledYaw = InterpolatedYaw;
				}
				BufferedInterp.bIsExtrapolating = false;
			}

			// 5b. Adaptive buffer delay: grow when extrapolating, shrink when stable.
			// A stopped entity sends nothing new, so extrapolating past a zero-velocity snapshot is expected.
			if (Params.bAdaptiveBufferDelay)
			{
				if (BufferedInterp.bIsExtrapolating && !Newest.Velocity.IsNearlyZero())
				{
					BufferedInterp.AdaptiveDelay = FMath::Min(
						BufferedInterp.AdaptiveDelay + Params.AdaptiveGrowRate * DeltaTime,
						Params.AdaptiveDelayMax);
				}
				else
				{
					BufferedInterp.AdaptiveDelay = FMath::Max(
						BufferedInterp.AdaptiveDelay - Params.AdaptiveShrinkRate * DeltaTime,
						BaseBufferDelay);
				}
			}

			// 6. Publish the sampled velocity
			if (!FMath::IsNearlyZero(DeltaTime))
			{
				BufferedInterp.LocalVelocity = (NewLocation - OldLocation) / DeltaTime;
			}
			VelocityFragment.Value = SampledVelocity;

			// 7. Rotation
			FQuat TargetRotation;
			bool bUpdateRotation = false;

			if (Params.bOrientTowardMovement)
			{
				FVector VelocityXY = BufferedInterp.LocalVelocity;
				VelocityXY.Z = 0.f;
				if (VelocityXY.SizeSquared2D() > 100.f)
				{
					bUpdateRotation = true;
					TargetRotation = FRotationMatrix::MakeFromXZ(VelocityXY, FVector::UpVector).ToQuat();
				}
			}
			else
			{
				bUpdateRotation = true;
				TargetRotation = FQuat::MakeFromEuler(FVector(0.f, 0.f, SampledYaw));
			}

			if (bUpdateRotation)
			{
				BufferedInterp.CurrentRotation = FMath::QInterpTo(
					BufferedInterp.CurrentRotation, TargetRotation,
					DeltaTime, Params.RotationLerpSpeed);
				InterpolatedTransform.SetRotation(BufferedInterp.CurrentRotation);
			}

			// 8. Update position
			InterpolatedTransform.SetLocation(NewLocation);
		}
	});
}

UMassCharacterInstanceProcessor::UMassCharacterInstanceProcessor()
: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);

	bAutoRegisterWithProcessingPhases = true;

	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterVisualization;

	// Requires Game Thread to call into ISMC unfortunately
	bRequiresGameThreadExecution = true;
}

void UMassCharacterInstanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddSubsystemRequirement<UMassActorSubsystem>(EMassFragmentAccess::ReadWrite);

	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly);

	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FMassActorFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FMassCharacterVisualizationFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::All);
	// Needed for LOD significance when tearing down the SKM instance in the local-visualization-disabled branch.
	EntityQuery.AddRequirement<FMassRepresentationLODFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::All);
}

void UMassCharacterInstanceProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& QueryContext)
	{
		UMassCharacterSubsystem* CharacterSubsystem = QueryContext.GetMutableSubsystem<UMassCharacterSubsystem>();
		if (CharacterSubsystem == nullptr)
		{
			return;
		}

		UMassActorSubsystem* ActorSubsystem = QueryContext.GetMutableSubsystem<UMassActorSubsystem>();
		if (ActorSubsystem == nullptr)
		{
			return;
		}
		
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = QueryContext.GetFragmentView<FMassNetworkIDFragment>();
		const TArrayView<FMassRepresentationFragment> RepresentationList = QueryContext.GetMutableFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassRepresentationLODFragment> LODList = QueryContext.GetFragmentView<FMassRepresentationLODFragment>();

		TArrayView<FMassActorFragment> ActorList = QueryContext.GetMutableFragmentView<FMassActorFragment>();
		TArrayView<FMassCharacterVisualizationFragment> VisualizationList = QueryContext.GetMutableFragmentView<FMassCharacterVisualizationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = QueryContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassNetworkIDFragment& NetIDFragment = NetIDList[EntityIt];
			FMassActorFragment& ActorFragment = ActorList[EntityIt];
			FMassCharacterVisualizationFragment& VisualizationFragment = VisualizationList[EntityIt];
			FMassRepresentationFragment& RepresentationFragment = RepresentationList[EntityIt];

			// Game code (e.g. a death handler swapping to a local ragdoll) can suppress the Mass
			// visualization for this entity. Tear down any existing skinned-mesh instance, drop the
			// desc handle so the creation branch below stays dormant, and force CurrentRepresentation
			// to None so the standard representation updater stops touching it.
			if (CharacterSubsystem->IsLocalVisualizationDisabledForEntity(NetIDFragment.NetID))
			{
				UE::MassCharacters::Private::RemoveSkinnedMeshInstance(*CharacterSubsystem, QueryContext.GetEntity(EntityIt), RepresentationFragment,
					VisualizationFragment.AttachmentHandle, LODList[EntityIt].LODSignificance);
				RepresentationFragment.CurrentRepresentation = EMassRepresentationType::None;
				RepresentationFragment.SkinnedMeshDescHandle = FSkinnedMeshInstanceVisualizationDescHandle();
				VisualizationFragment.VisualizationHandle = FSkinnedMeshInstanceVisualizationDescHandle();
				VisualizationFragment.AttachmentHandle = FSkinnedMeshInstanceVisualizationDescHandle();
				continue;
			}

			// If there's an actual replicated Pawn for this entity, disable Mass representation.
			// UpdatePawnVisualizationStatus performs a single map lookup, checks cosmetics readiness,
			// sets mesh visibility, and returns the spawned pawn - replacing 4-5 separate lookups.
			ACharacter* SpawnedPawn = nullptr;
			const bool bIsPawnVisualizationReady = CharacterSubsystem->UpdatePawnVisualizationStatus(NetIDFragment.NetID, SpawnedPawn);

			if (!bIsPawnVisualizationReady)
			{
				// No ready pawn for this entity, so it renders through Mass and its actor slot must hold
				// no pawn. This also clears a previously bound pawn when one de-promotes.
				ActorFragment.ResetAndUpdateHandleMap(ActorSubsystem);
			}
			else if (SpawnedPawn && SpawnedPawn != ActorFragment.Get())
			{
				const FMassEntityHandle Entity = QueryContext.GetEntity(EntityIt);

				// SetAndUpdateHandleMap requires an empty slot, so clear any prior binding (such as a
				// different pawn from an earlier promotion) before adopting the new pawn.
				ActorFragment.ResetAndUpdateHandleMap(ActorSubsystem);
				ActorFragment.SetAndUpdateHandleMap(Entity, SpawnedPawn, false);
			}
		}
	});
}

UMassCharacterPawnReplicationFilterProcessor::UMassCharacterPawnReplicationFilterProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server);
	
	// TODO: Check whether this is really needed, setting for now to avoid any issues
	bRequiresGameThreadExecution = true;
}

void UMassCharacterPawnReplicationFilterProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	
	// TODO: We only need read access for these at init/first execution time.
	// Possibly separate into a different processor or initialize somewhere else
	EntityQuery.AddRequirement<FMassCharacterPawnReplicationFilterFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddSharedRequirement<FMassCharacterPawnReplicationFilterSharedFragment>(EMassFragmentAccess::ReadWrite);
	
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);

	ProcessorRequirements.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterPawnReplicationFilterProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	const bool bHasEntities = EntityQuery.HasMatchingEntities();

	// Clean up stale data when network connection changes
	CleanupStaleConnectionIds(Context, bHasEntities);

	// Nothing else to do if there are no matching entities in the world
	if (!bHasEntities)
	{
		return;
	}
	
	UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(Context.GetWorld());
	if (!ensure(ReplicationSystem))
	{
		return;
	}
	UEngineReplicationBridge* ReplicationBridge = Cast<UEngineReplicationBridge>(ReplicationSystem->GetReplicationBridge());
	if (!ensure(ReplicationBridge))
	{
		return;
	}
	
	UMassCharacterSubsystem* CharacterSubsystem = Context.GetMutableSubsystem<UMassCharacterSubsystem>();

	// One timestamp for the whole tick, so every spawn time recorded this frame agrees and the
	// hysteresis window is measured against a single "now".
	const double CurrentTimeSeconds = FPlatformTime::Seconds();

	// Group viewpoints by client connection so split-screen players on the same connection contribute together.
	// CameraLocations/CameraDirections drive significance angle tests. PawnLocations drive proximity (camera fallback when no pawn).
	// Built once per tick and reused across every archetype below.
	ViewersByConnection.Reset();
	for (FConstPlayerControllerIterator PlayerIterator = Context.GetWorld()->GetPlayerControllerIterator(); PlayerIterator; ++PlayerIterator)
	{
		APlayerController* PlayerController = PlayerIterator->Get();
		if (!PlayerController)
		{
			continue;
		}
		// Use the actual camera viewpoint so the angle test honors aim pitch
		// (Mass LOD may be configured to report pawn yaw only)
		FVector CameraLocation;
		FRotator CameraRotation;
		PlayerController->GetPlayerViewPoint(CameraLocation, CameraRotation);

		// Pawn location is the stable reference for proximity. Camera fallback when no pawn.
		const APawn* OwnedPawn = PlayerController->GetPawn();
		const FVector PawnLocation = OwnedPawn ? OwnedPawn->GetActorLocation() : CameraLocation;

		const UE::Net::FNetHandle PCNetHandle = UE::Net::FReplicationSystemUtil::GetNetHandle(PlayerController);
		const UE::Net::FNetRefHandle PCRefHandle = ReplicationBridge->GetReplicatedRefHandle(PCNetHandle);
		const uint32 ConnectionId = ReplicationSystem->GetOwningNetConnection(PCRefHandle);

		// A PC with no owning connection has nothing to replicate to. Skipping also keeps the map
		// free of an entry keyed 0, which would otherwise match every unowned entity's
		// OwningConnectionId below and force-replicate the whole population to a connection that
		// does not exist.
		if (ConnectionId == UE::Net::InvalidConnectionId)
		{
			UE_CLOGF(!bWarnedMissingOwningConnection, LogMassCharacters, Warning,
				"PlayerController %ls has no owning net connection; skipping it as a replication viewer. Logged once per processor instance.",
				*GetNameSafe(PlayerController));
			bWarnedMissingOwningConnection = true;
			continue;
		}

		FConnectionViewers& Viewers = ViewersByConnection.FindOrAdd(ConnectionId);
		if (!Viewers.ConfigBearingPC.IsValid())
		{
			// First-PC-wins on this connection. Safe because cvars are process-global: in
			// split-screen, every local PC pushes an identical FMassCharacterClientConfig to the
			// server, so whichever PC is iterated first resolves to the same stored payload.
			Viewers.ConfigBearingPC = PlayerController;
		}
		Viewers.CameraLocations.Add(CameraLocation);
		Viewers.CameraDirections.Add(CameraRotation.Vector());
		Viewers.PawnLocations.Add(PawnLocation);
	}

	// Group entities by the config bound to their chunk. Driving the work from what the chunks
	// actually hold, rather than from every shared fragment instance ever created, also means a
	// config whose entities have all been destroyed costs nothing (the shared fragment container
	// has no removal path, so such instances linger for the entity manager's lifetime).
	{
		QUICK_SCOPE_CYCLE_COUNTER(GatherEntitiesByConfig)

		for (TPair<const FMassCharacterPawnReplicationFilterSharedFragment*, TArray<FMassEntityHandle>>& Pair : HandlesByConfig)
		{
			Pair.Value.Reset();
		}

		EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
		{
			TArray<FMassEntityHandle>& Handles = HandlesByConfig.FindOrAdd(
				&ChunkContext.GetSharedFragment<FMassCharacterPawnReplicationFilterSharedFragment>());
			for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				Handles.Add(ChunkContext.GetEntity(EntityIt));
			}
		});

		for (TPair<const FMassCharacterPawnReplicationFilterSharedFragment*, TArray<FMassEntityHandle>>& Pair : HandlesByConfig)
		{
			TArray<FMassArchetypeEntityCollection>& Collections = CollectionsByConfig.FindOrAdd(Pair.Key);
			Collections.Reset();
			if (Pair.Value.Num() > 0)
			{
				// One entity is visited once, so duplicates are impossible by construction.
				UE::Mass::Utils::CreateEntityCollections(EntityManager, Pair.Value,
					FMassArchetypeEntityCollection::NoDuplicates, Collections);
			}
		}
	}

	// Collections stay valid for the rest of Execute: phase execution suppresses command flushing,
	// so no entity is created or destroyed while we are iterating.
	for (const TPair<const FMassCharacterPawnReplicationFilterSharedFragment*, TArray<FMassEntityHandle>>& ConfigPair : HandlesByConfig)
	{
		if (ConfigPair.Value.IsEmpty())
		{
			continue;
		}

		const FMassCharacterPawnReplicationFilterSharedFragment& ReplicationFilterSharedFragment = *ConfigPair.Key;
		const TArray<FMassArchetypeEntityCollection>& ConfigCollections = CollectionsByConfig.FindChecked(ConfigPair.Key);

		// Resolved once per config: the weak pointer would otherwise be dereferenced per entity per
		// viewer per connection.
		UMassCharacterSignificanceHandler* SignificanceCalculator = ReplicationFilterSharedFragment.SignificanceCalculator.Get();
		if (SignificanceCalculator == nullptr)
		{
			UE_LOGF(LogMassCharacters, Warning, "No significance calculator set! No Pawns will be replicated");
			continue;
		}

		// For each client connection
		for (TPair<uint32, FConnectionViewers>& ConnectionPair : ViewersByConnection)
		{
			QUICK_SCOPE_CYCLE_COUNTER(ProcessConnection)

			const uint32 ClientConnectionId = ConnectionPair.Key;
			const FConnectionViewers& Viewers = ConnectionPair.Value;

			// Start from trait values; merge only the fields the client has explicitly overridden via
			// cvar. Fields the client left at constructor default keep the trait's authored value.
			APlayerController* ConfigBearingPC = Viewers.ConfigBearingPC.Get();
			FMassCharacterClientConfig ResolvedConfig;
			ResolvedConfig.MinPawnsPerClient        = static_cast<int32>(ReplicationFilterSharedFragment.MinPawnsPerClient);
			ResolvedConfig.MaxPawnsPerClient        = static_cast<int32>(ReplicationFilterSharedFragment.MaxPawnsPerClient);
			ResolvedConfig.MinReplicatedTimeSeconds = ReplicationFilterSharedFragment.MinReplicatedTimeSeconds;
			ResolvedConfig.ProximityReplicateCount  = static_cast<int32>(ReplicationFilterSharedFragment.ProximityReplicateCount);
			ResolvedConfig.ProximityReplicateDistance = ReplicationFilterSharedFragment.ProximityReplicateDistance;
			ResolvedConfig.bOptedIn = false;
			if (CharacterSubsystem != nullptr && ConfigBearingPC != nullptr)
			{
				FMassCharacterClientConfig Stored;
				if (CharacterSubsystem->TryGetClientConfig(ConfigBearingPC, ReplicationFilterSharedFragment.CVarPrefix, Stored))
				{
					// Re-clamp on read: RegisterPrefix's last-write-wins on clamp ranges means a
					// tighter range registered after Stored was captured would otherwise leak past.
					FMassCharacterCVarRegistry::ClampToBindings(ReplicationFilterSharedFragment.CVarPrefix, Stored);
					FMassCharacterCVarRegistry::ApplyMaskedOverrides(Stored, ResolvedConfig);
				}
			}

			// Bypass mode (opt-in required, client not opted in): force every unlocked entity and the
			// connection's own pawn to replicate, as if selective filtering weren't installed. The pending-init
			// token is intentionally NOT consumed here so the OFF->ON edge survives bypass ticks and fires on
			// the first opted-in tick to flush this state.
			//
			// Cost note: walks every chunk and probes TMap per entity per opted-out connection per
			// tick. Mutation is edge-triggered, but iteration + probe are not. For high-entity counts
			// with many opted-out connections, replace with edge-triggered force-flag + a Mass
			// observer on FMassCharacterPawnReplicationFilterFragment::Add.
			if (ReplicationFilterSharedFragment.bRequiresClientOptIn && !ResolvedConfig.bOptedIn)
			{
				EntityQuery.ForEachEntityChunkInCollections(ConfigCollections, Context,
					[ClientConnectionId, CurrentTimeSeconds](FMassExecutionContext& Context)
				{
					UMassCharacterSubsystem* InnerCharacterSubsystem = Context.GetMutableSubsystem<UMassCharacterSubsystem>();
					if (InnerCharacterSubsystem == nullptr)
					{
						return;
					}

					TArrayView<FMassCharacterPawnReplicationFilterFragment> ReplicationFilterList =
						Context.GetMutableFragmentView<FMassCharacterPawnReplicationFilterFragment>();
					for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
					{
						FMassCharacterPawnReplicationFilterFragment& ReplicationFilterFragment = ReplicationFilterList[EntityIt];
						if (!ReplicationFilterFragment.IsValid())
						{
							continue;
						}
						const bool bIsOwnPawn = ReplicationFilterFragment.OwningConnectionId == ClientConnectionId;
						if (ReplicationFilterFragment.bReplicationLocked && !bIsOwnPawn)
						{
							continue;
						}
						if (!ReplicationFilterFragment.PawnSpawnTime.Contains(ClientConnectionId))
						{
							ReplicationFilterFragment.PawnSpawnTime.Add(ClientConnectionId, CurrentTimeSeconds);
							InnerCharacterSubsystem->SetPawnReplicatedToConnection(ReplicationFilterFragment.NetRefHandle, ClientConnectionId, true);
						}
					}
				});
				// Bypass replicates every unlocked entity, which ends any over-Max episode on this pair.
				LockedOverMaxConnections.Remove(
					TPair<const FMassCharacterPawnReplicationFilterSharedFragment*, uint32>(ConfigPair.Key, ClientConnectionId));
				continue;
			}

			// On the first opted-in tick after bypass, clear the forced PawnSpawnTime entries so
			// significance starts from a clean slate.
			const bool bConsumePendingInit = (CharacterSubsystem != nullptr && ConfigBearingPC != nullptr)
				? CharacterSubsystem->ConsumePendingReplicationInit(ConfigBearingPC, ReplicationFilterSharedFragment.CVarPrefix)
				: false;

			if (bConsumePendingInit)
			{
				EntityQuery.ForEachEntityChunkInCollections(ConfigCollections, Context,
					[ClientConnectionId](FMassExecutionContext& Context)
				{
					UMassCharacterSubsystem* InnerCharacterSubsystem = Context.GetMutableSubsystem<UMassCharacterSubsystem>();
					if (InnerCharacterSubsystem == nullptr)
					{
						return;
					}

					TArrayView<FMassCharacterPawnReplicationFilterFragment> ReplicationFilterList =
						Context.GetMutableFragmentView<FMassCharacterPawnReplicationFilterFragment>();
					for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
					{
						FMassCharacterPawnReplicationFilterFragment& ReplicationFilterFragment = ReplicationFilterList[EntityIt];
						if (!ReplicationFilterFragment.IsValid() || ReplicationFilterFragment.bReplicationLocked)
						{
							continue;
						}
						if (ReplicationFilterFragment.PawnSpawnTime.Contains(ClientConnectionId))
						{
							ReplicationFilterFragment.PawnSpawnTime.Remove(ClientConnectionId);
							InnerCharacterSubsystem->SetPawnReplicatedToConnection(ReplicationFilterFragment.NetRefHandle, ClientConnectionId, false);
						}
					}
				});
			}

			EntitySignificances.Reset();
			EntityHandles.Reset();
			ProximityCandidates.Reset();
			int32 LockedReplicatedCount = 0;

			{
				QUICK_SCOPE_CYCLE_COUNTER(CalculateSignificance)

				const float ProximityDistanceSq = FMath::Square(ResolvedConfig.ProximityReplicateDistance);
				const bool bProximityEnabled = ResolvedConfig.ProximityReplicateCount > 0;

				// Go through this config's entities and calculate significance relative to this connection
				EntityQuery.ForEachEntityChunkInCollections(ConfigCollections, Context,
					[this, &Viewers, &LockedReplicatedCount, bProximityEnabled, ProximityDistanceSq, ClientConnectionId, SignificanceCalculator,
						CurrentTimeSeconds]
					(FMassExecutionContext& Context)
				{
					TConstArrayView<FTransformFragment> TransformList = Context.GetFragmentView<FTransformFragment>();
					TArrayView<FMassCharacterPawnReplicationFilterFragment> ReplicationFilterList =
						Context.GetMutableFragmentView<FMassCharacterPawnReplicationFilterFragment>();
					for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
					{
						FMassCharacterPawnReplicationFilterFragment& ReplicationFilterFragment = ReplicationFilterList[EntityIt];
						if (!ReplicationFilterFragment.IsValid())
						{
							continue;
						}

						// Locked entities keep their decision and stay out of the ranking. A connection's local pawn still
						// replicates to it, since the early out below skips the main pass.
						if (ReplicationFilterFragment.bReplicationLocked)
						{
							const bool bIsOwnPawn = ReplicationFilterFragment.OwningConnectionId == ClientConnectionId;
							const bool bIsReplicated = ReplicationFilterFragment.PawnSpawnTime.Contains(ClientConnectionId);
							if (bIsOwnPawn && !bIsReplicated)
							{
								ReplicationFilterFragment.PawnSpawnTime.Add(ClientConnectionId, CurrentTimeSeconds);
								Context.GetMutableSubsystemChecked<UMassCharacterSubsystem>().SetPawnReplicatedToConnection(
									ReplicationFilterFragment.NetRefHandle, ClientConnectionId, true);
							}
							else if (!bIsOwnPawn && bIsReplicated)
							{
								++LockedReplicatedCount;
							}
							continue;
						}

						const FTransformFragment& TransformFragment = TransformList[EntityIt];

						FTransform AdjustedTransform = TransformFragment.GetTransform();
						AdjustedTransform.AddToTranslation(FVector(0, 0, ReplicationFilterFragment.CapsuleHalfHeight));
						const FVector LiftedEntityLocation = AdjustedTransform.GetLocation();

						// Take the highest significance across all cameras on this connection.
						float LargestSignificance = 0.f;
						for (int32 ViewerIndex = 0; ViewerIndex < Viewers.CameraLocations.Num(); ++ViewerIndex)
						{
							const float ViewerSignificance = SignificanceCalculator->GetReplicationSignificance(
								Viewers.CameraLocations[ViewerIndex], Viewers.CameraDirections[ViewerIndex], AdjustedTransform,
								ReplicationFilterFragment.CapsuleRadius, ReplicationFilterFragment.CapsuleHalfHeight);
							LargestSignificance = FMath::Max(LargestSignificance, ViewerSignificance);
						}
						const FMassEntityHandle EntityHandle = Context.GetEntity(EntityIt);
						EntitySignificances.Add(LargestSignificance);
						EntityHandles.Add(EntityHandle);

						ReplicationFilterFragment.EntitySignificance = LargestSignificance;

						// Track proximity to any pawn on this connection. Owning entity is always
						// replicated unconditionally, so don't waste a forced slot on it.
						if (bProximityEnabled && ReplicationFilterFragment.OwningConnectionId != ClientConnectionId)
						{
							double MinDistSq = TNumericLimits<double>::Max();
							for (int32 ViewerIndex = 0; ViewerIndex < Viewers.PawnLocations.Num(); ++ViewerIndex)
							{
								const double DistSq = FVector::DistSquared(Viewers.PawnLocations[ViewerIndex], LiftedEntityLocation);
								MinDistSq = FMath::Min(MinDistSq, DistSq);
							}
							if (MinDistSq < ProximityDistanceSq)
							{
								ProximityCandidates.Add({ EntityHandle, MinDistSq });
							}
						}
					}
				});
			}

			// Early out if there's no entities being considered. Locked entities keep their decision, so they need no pass.
			if (EntitySignificances.Num() == 0)
			{
				ReportLockedPawnsOverMax(ConfigPair.Key, ClientConnectionId, LockedReplicatedCount,
					FMath::Max(0, ResolvedConfig.MaxPawnsPerClient), LockedReplicatedCount);
				continue;
			}

			// Build the forced-replicate set from the closest proximity candidates.
			// Capped so it never displaces Min and never exceeds Max. Guards Min > Max misconfig.
			const int32 ResolvedMin = FMath::Max(0, ResolvedConfig.MinPawnsPerClient);
			const int32 ResolvedMax = FMath::Max(0, ResolvedConfig.MaxPawnsPerClient);
			const int32 ResolvedProximity = FMath::Max(0, ResolvedConfig.ProximityReplicateCount);
			const uint32 ForcedCap = (ResolvedMax > ResolvedMin)
				? static_cast<uint32>(ResolvedMax - ResolvedMin)
				: 0u;
			const uint32 ForcedCount = FMath::Min(static_cast<uint32>(ResolvedProximity), ForcedCap);

			ForcedSet.Reset();
			if (ForcedCount > 0 && ProximityCandidates.Num() > 0)
			{
				ProximityCandidates.Sort([](const FProximityCandidate& A, const FProximityCandidate& B)
			{
				return A.SqrDistance < B.SqrDistance;
			});
				const uint32 NumForced = FMath::Min(ForcedCount, static_cast<uint32>(ProximityCandidates.Num()));
				ForcedSet.Reserve(NumForced);
				for (uint32 Idx = 0; Idx < NumForced; ++Idx)
				{
					ForcedSet.Add(ProximityCandidates[Idx].EntityHandle);
				}
			}

			// Build the non-forced significance list for threshold computation. Forced entities are
			// excluded so Min still draws from significance ranks alone.
			NonForcedSignificances.Reset();
			NonForcedSignificances.Reserve(EntitySignificances.Num());
			for (int32 Idx = 0; Idx < EntitySignificances.Num(); ++Idx)
			{
				if (!ForcedSet.Contains(EntityHandles[Idx]))
				{
					NonForcedSignificances.Add(EntitySignificances[Idx]);
				}
			}
			NonForcedSignificances.Sort([](const float& A, const float& B)
			{
				return A > B;
			});

			// Locked pawns absorb the budget above Min that forced pawns leave, and any beyond that replicate over Max.
			const int32 BudgetAboveMin = FMath::Max(0, ResolvedMax - ResolvedMin - ForcedSet.Num());
			const int32 BudgetedLockedCount = FMath::Min(LockedReplicatedCount, BudgetAboveMin);

			int32 ReplicatedCount = 0;

			// Calculate whether to replicate pawns with hysteresis
			EntityQuery.ForEachEntityChunkInCollections(ConfigCollections, Context,
				[this, ClientConnectionId, &ResolvedConfig, &ReplicatedCount, ResolvedMin, ResolvedMax, BudgetedLockedCount, CurrentTimeSeconds]
				(FMassExecutionContext& Context)
			{
				check(NonForcedSignificances.Num() > 0 || ForcedSet.Num() > 0);

				UMassCharacterSubsystem* CharacterSubsystem = Context.GetMutableSubsystem<UMassCharacterSubsystem>();
				if (CharacterSubsystem == nullptr)
				{
					return;
				}

				const bool bHasNonForced = NonForcedSignificances.Num() > 0;
				const int32 EffectiveMaxBudget = FMath::Max(0, ResolvedMax - ForcedSet.Num() - BudgetedLockedCount);
				const int32 MinPawnIndex = bHasNonForced ?
					FMath::Clamp(ResolvedMin - 1, 0, NonForcedSignificances.Num() - 1) : 0;
				const int32 MaxPawnIndex = bHasNonForced ?
					FMath::Clamp(EffectiveMaxBudget - 1, 0, NonForcedSignificances.Num() - 1) : 0;

				const float SignificanceForMinPawnCount = bHasNonForced ? NonForcedSignificances[MinPawnIndex] : 0.f;
				const float SignificanceForMaxPawnCount = bHasNonForced ? NonForcedSignificances[MaxPawnIndex] : 0.f;

				const int32 MedianPawnIndex = (MinPawnIndex + MaxPawnIndex) / 2;
				const float MedianSignificance = bHasNonForced ? NonForcedSignificances[MedianPawnIndex] : 0.f;
					
				const TArrayView<FMassCharacterPawnReplicationFilterFragment> ReplicationFilterList =
					Context.GetMutableFragmentView<FMassCharacterPawnReplicationFilterFragment>();

				// Determine for each entity whether it should be replicated based on the ForcedSet & significance 
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					FMassCharacterPawnReplicationFilterFragment& ReplicationFilterFragment = ReplicationFilterList[EntityIt];
					if (!ReplicationFilterFragment.IsValid())
					{
						continue;
					}
					
					bool bWasReplicated = ReplicationFilterFragment.PawnSpawnTime.Contains(ClientConnectionId);

					bool bShouldReplicate;
					if (ClientConnectionId == ReplicationFilterFragment.OwningConnectionId)
					{
						// Always replicate own pawn regardless of settings
						bShouldReplicate = true;
					}
					else if (ReplicationFilterFragment.bReplicationLocked)
					{
						bShouldReplicate = bWasReplicated;
					}
					else if (ResolvedMax == 0)
					{
						// Never replicate non-owned pawns if target replicated count is 0
						bShouldReplicate = false;
					}
					else if (ForcedSet.Contains(Context.GetEntity(EntityIt)))
					{
						// Always replicate if in forced replication set
						bShouldReplicate = true;
					}
					else
					{
						float EntitySignificance = ReplicationFilterFragment.EntitySignificance;

						if (!bHasNonForced || EffectiveMaxBudget == 0)
						{
							// Forced replicates have consumed the entire Max budget; no room for sig-driven entries.
							bShouldReplicate = false;
						}
						else if (EntitySignificance >= SignificanceForMinPawnCount)
						{
							// If significance puts us below min pawn count, always replicate
							bShouldReplicate = true;
						}
						else if (EntitySignificance <= SignificanceForMaxPawnCount)
						{
							// If significance puts us after max pawn count, force not replicated
							bShouldReplicate = false;
						}
						else
						{
							if (bWasReplicated)
							{
								// TODO: Investigate whether we can lean on Iris' native hysteresis logic instead of rolling our own.
								// Keeping this code for now since we may want to add more specific rules down the road.
								
								// Apply time based hysteresis
								// If spawned for less than X seconds, keep spawned
								const double& SpawnTime = ReplicationFilterFragment.PawnSpawnTime.FindChecked(ClientConnectionId);
								double TimeSinceSpawned = CurrentTimeSeconds - SpawnTime;

								if (TimeSinceSpawned < ResolvedConfig.MinReplicatedTimeSeconds)
								{
									bShouldReplicate = true;
								}
								// Apply significance based hysteresis
								// If replicated and significance smaller than median, despawn
								else if (EntitySignificance < MedianSignificance)
								{
									bShouldReplicate = false;
								}
								else 
								{
									// Default: keep spawned for now
									bShouldReplicate = true;
								}
							}
							else
							{
								// Do not replicate preemptively
								bShouldReplicate = false;
							}
						}
					}

					if (!bWasReplicated && bShouldReplicate)
					{
						ReplicationFilterFragment.PawnSpawnTime.Add(ClientConnectionId, CurrentTimeSeconds);
					}
					else if (bWasReplicated && !bShouldReplicate)
					{
						ReplicationFilterFragment.PawnSpawnTime.Remove(ClientConnectionId);
					}

					if (bWasReplicated != bShouldReplicate)
					{
						CharacterSubsystem->SetPawnReplicatedToConnection(ReplicationFilterFragment.NetRefHandle, ClientConnectionId, bShouldReplicate);
					}

					if (bShouldReplicate && ClientConnectionId != ReplicationFilterFragment.OwningConnectionId)
					{
						++ReplicatedCount;
					}
				}
			});

			ReportLockedPawnsOverMax(ConfigPair.Key, ClientConnectionId, ReplicatedCount, ResolvedMax, LockedReplicatedCount);
		}
	}
}

void UMassCharacterPawnReplicationFilterProcessor::ReportLockedPawnsOverMax(const FMassCharacterPawnReplicationFilterSharedFragment* Config,
	const uint32 ClientConnectionId, const int32 ReplicatedCount, const int32 MaxPawns, const int32 LockedReplicatedCount)
{
	const TPair<const FMassCharacterPawnReplicationFilterSharedFragment*, uint32> Key(Config, ClientConnectionId);
	const bool bUnlockedFitInMax = ReplicatedCount - LockedReplicatedCount <= MaxPawns;
	const bool bIsOverMax = LockedReplicatedCount > 0 && ReplicatedCount > MaxPawns && bUnlockedFitInMax;
	if (!bIsOverMax)
	{
		LockedOverMaxConnections.Remove(Key);
		return;
	}

	bool bAlreadyOverMax = false;
	LockedOverMaxConnections.Add(Key, &bAlreadyOverMax);
	UE_CLOGF(!bAlreadyOverMax, LogMassCharacters, Log,
		"Connection %u replicates %d pawns, over its Max of %d, while %d locked pawns hold their replication. CVarPrefix=%ls",
		ClientConnectionId, ReplicatedCount, MaxPawns, LockedReplicatedCount, *Config->CVarPrefix.ToString());
}

void UMassCharacterPawnReplicationFilterProcessor::CleanupStaleConnectionIds(FMassExecutionContext& Context, bool bHasEntities)
{
	UMassCharacterSubsystem* CharacterSubsystem = Context.GetMutableSubsystem<UMassCharacterSubsystem>();
	if (CharacterSubsystem == nullptr)
	{
		return;
	}

	const bool bFullReset = CharacterSubsystem->IsFullResetPending();
	const TSet<uint32>& PendingRemovals = CharacterSubsystem->GetPendingConnectionRemovals();

	if (bHasEntities)
	{
		if (bFullReset)
		{
			// OwningConnectionId is left alone: Iris repopulates it via OnReplicationStartedForIris
			// during system recreate.
			EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
			{
				for (FMassCharacterPawnReplicationFilterFragment& Fragment :
					ChunkContext.GetMutableFragmentView<FMassCharacterPawnReplicationFilterFragment>())
				{
					Fragment.PawnSpawnTime.Reset();
					// With every connection's decision gone there is nothing left to hold. Game code locks it again.
					Fragment.bReplicationLocked = false;
				}
			});
		}
		else if (!PendingRemovals.IsEmpty())
		{
			EntityQuery.ForEachEntityChunk(Context, [&PendingRemovals](FMassExecutionContext& ChunkContext)
			{
				for (FMassCharacterPawnReplicationFilterFragment& Fragment :
					ChunkContext.GetMutableFragmentView<FMassCharacterPawnReplicationFilterFragment>())
				{
					for (uint32 ConnectionId : PendingRemovals)
					{
						Fragment.PawnSpawnTime.Remove(ConnectionId);
					}
					// Clear stale owning-connection so a recycled ConnectionId does not grant a new
					// player force-ownership of entities their predecessor owned.
					if (PendingRemovals.Contains(Fragment.OwningConnectionId))
					{
						Fragment.OwningConnectionId = FMassCharacterPawnReplicationFilterFragment::NoOwningConnectionId;
					}
				}
			});
		}
	}

	if (bFullReset)
	{
		LockedOverMaxConnections.Reset();
	}
	else if (!PendingRemovals.IsEmpty())
	{
		for (auto It = LockedOverMaxConnections.CreateIterator(); It; ++It)
		{
			if (PendingRemovals.Contains(It->Value))
			{
				It.RemoveCurrent();
			}
		}
	}

	// Acknowledge the drain regardless of whether entities existed.
	CharacterSubsystem->ClearPendingConnectionRemovals();
	if (bFullReset)
	{
		CharacterSubsystem->ClearFullResetPending();
	}
}

UMassCharacterInstancedAnimationCalculatorProcessor::UMassCharacterInstancedAnimationCalculatorProcessor()
: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);

	bAutoRegisterWithProcessingPhases = true;

	// This takes a considerable time and only affects rendering, so it can run later in the frame and free up time for high priority tasks
	ProcessingPhase = EMassProcessingPhase::PostPhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterAnimationExtraction;

	// Accessing Actors subsystem requires the game thread
	bRequiresGameThreadExecution = true;
}

void UMassCharacterInstancedAnimationCalculatorProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassCharacterInstancedAnimationFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassActorFragment>(EMassFragmentAccess::ReadOnly);

	EntityQuery.AddConstSharedRequirement<FMassCharacterInstancedAnimationParameters>();
}

void UMassCharacterInstancedAnimationCalculatorProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
	{
		const TConstArrayView<FMassActorFragment> ActorList = Context.GetFragmentView<FMassActorFragment>();

		const FMassCharacterInstancedAnimationParameters& InstancedAnimationParameters = Context.GetConstSharedFragment<FMassCharacterInstancedAnimationParameters>();
		TArrayView<FMassCharacterInstancedAnimationFragment> InstancedAnimationList = Context.GetMutableFragmentView<FMassCharacterInstancedAnimationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			FMassCharacterInstancedAnimationFragment& InstancedAnimationFragment = InstancedAnimationList[EntityIt];

			InstancedAnimationFragment.BlendSpaceLayers.Reset();
			InstancedAnimationFragment.ManualLayers.Reset();

			if (!InstancedAnimationParameters.AnimationSelectorObject.IsValid())
			{
				continue;
			}

			const FMassActorFragment& ActorInfo = ActorList[EntityIt];
			const AActor* Actor = ActorInfo.Get();


			// Always update AutoPlay sequence index (layer 0)
			uint8 AnimationIndex = InstancedAnimationParameters.AnimationSelectorObject->GetAnimationForActor(Actor);
			if (AnimationIndex != InstancedAnimationFragment.AnimationIndex)
			{
				InstancedAnimationFragment.AnimationIndex = AnimationIndex;
			}

			// Update BlendSpace layers
			InstancedAnimationParameters.AnimationSelectorObject->GetBlendSpaceLayersForActor(Actor, InstancedAnimationFragment.BlendSpaceLayers);

			// Update Manual layers
			InstancedAnimationParameters.AnimationSelectorObject->GetManualLayersForActor(Actor, InstancedAnimationFragment.ManualLayers);
		}
	});
}

UMassCharacterInstancedAnimationProcessor::UMassCharacterInstancedAnimationProcessor()
: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);

	bAutoRegisterWithProcessingPhases = true;

	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterVisualization;

	// Must run after InstanceProcessor writes representation state, and before
	// UMassConsumeInstancedSkinnedMeshAnimationProcessor (Representation group) consumes the data.
	ExecutionOrder.ExecuteAfter.Add(UMassCharacterInstanceProcessor::StaticClass()->GetFName());
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Representation);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::VisualizationProcessing);
}

void UMassCharacterInstancedAnimationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRepresentationAnimationFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassCharacterInstancedAnimationFragment>(EMassFragmentAccess::ReadOnly);

	EntityQuery.AddRequirement<FMassRepresentationAnimationBlendSpaceLayersFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassRepresentationAnimationManualLayersFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

void UMassCharacterInstancedAnimationProcessor::Execute(FMassEntityManager& InEntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& QueryContext)
		{
			TConstArrayView<FMassCharacterInstancedAnimationFragment> InstancedAnimationList = QueryContext.GetFragmentView<FMassCharacterInstancedAnimationFragment>();
			TArrayView<FMassRepresentationAnimationFragment> AnimationList = QueryContext.GetMutableFragmentView<FMassRepresentationAnimationFragment>();
			TArrayView<FMassRepresentationAnimationBlendSpaceLayersFragment> AnimationBlendspaceLayersList = QueryContext.GetMutableFragmentView<FMassRepresentationAnimationBlendSpaceLayersFragment>();
			TArrayView<FMassRepresentationAnimationManualLayersFragment> AnimationManualLayersList = QueryContext.GetMutableFragmentView<FMassRepresentationAnimationManualLayersFragment>();

			const bool bHasBlendspaceLayers = (AnimationBlendspaceLayersList.Num() > 0);
			const bool bHasManualLayers = (AnimationManualLayersList.Num() > 0);

			for (FMassExecutionContext::FEntityIterator EntityIt = QueryContext.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassCharacterInstancedAnimationFragment& CharacterInstancedAnimationFragment = InstancedAnimationList[EntityIt];
				FMassRepresentationAnimationFragment& AnimationFragment = AnimationList[EntityIt];

				// Always write AutoPlay data (layer 0)
				AnimationFragment.AnimData.SequenceIndex = CharacterInstancedAnimationFragment.AnimationIndex;

				if (bHasBlendspaceLayers)
				{
					FMassRepresentationAnimationBlendSpaceLayersFragment& AnimationBlendspaceLayers = AnimationBlendspaceLayersList[EntityIt];
					AnimationBlendspaceLayers.BlendSpaceLayers = CharacterInstancedAnimationFragment.BlendSpaceLayers;
				}

				if (bHasManualLayers)
				{
					FMassRepresentationAnimationManualLayersFragment& AnimationManualLayers = AnimationManualLayersList[EntityIt];
					AnimationManualLayers.ManualLayers = CharacterInstancedAnimationFragment.ManualLayers;
				}
			}
		});
}

UMassCharacterVisualizationInstanceRemover::UMassCharacterVisualizationInstanceRemover()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
	ObservedTypes.Add(FMassCharacterVisualizationFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
	// Accessing ISKM components on the representation subsystem requires the game thread
	bRequiresGameThreadExecution = true;
}

void UMassCharacterVisualizationInstanceRemover::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassCharacterVisualizationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationLODFragment>(EMassFragmentAccess::ReadOnly);
	// Needed to clear any LocallyDisabledVisualizations entry keyed by this entity's NetID.
	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddSharedRequirement<FMassRepresentationSubsystemSharedFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterVisualizationInstanceRemover::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
	{
		UMassRepresentationSubsystem* RepresentationSubsystem = Context.GetMutableSharedFragment<FMassRepresentationSubsystemSharedFragment>().GetRepresentationSubsystem();
		if (!ensure(RepresentationSubsystem))
		{
			return;
		}

		UMassCharacterSubsystem* CharacterSubsystem = Context.GetMutableSubsystem<UMassCharacterSubsystem>();

		const TConstArrayView<FMassRepresentationFragment> RepresentationList = Context.GetFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassRepresentationLODFragment> LODList = Context.GetFragmentView<FMassRepresentationLODFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = Context.GetFragmentView<FMassNetworkIDFragment>();
		const TConstArrayView<FMassCharacterVisualizationFragment> VisualizationList = Context.GetFragmentView<FMassCharacterVisualizationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			UE::MassCharacters::Private::RemoveSkinnedMeshInstance(*RepresentationSubsystem, Context.GetEntity(EntityIt),
				RepresentationList[EntityIt], VisualizationList[EntityIt].AttachmentHandle, LODList[EntityIt].LODSignificance);

			if (CharacterSubsystem && !NetIDList.IsEmpty())
			{
				CharacterSubsystem->SetLocalVisualizationDisabledForEntity(NetIDList[EntityIt].NetID, false);
			}
		}
	});
}

UMassCharacterVisInitProcessor::UMassCharacterVisInitProcessor()
	: EntityQuery(*this)
	, RebindAllQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client);
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterVisualization;
	// Refs applied in the spawn frame bind before the first instance is added.
	// A later key change rebinds the entity through UMassCharacterSubsystem::BindVisualization.
	ExecutionOrder.ExecuteAfter.Add(UMassNetClientApplyProcessor::StaticClass()->GetFName());
	ExecutionOrder.ExecuteBefore.Add(UMassCharacterInstanceProcessor::StaticClass()->GetFName());
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Representation);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::VisualizationProcessing);
	// Desc registration goes through the representation subsystem.
	bRequiresGameThreadExecution = true;
}

void UMassCharacterVisInitProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddTagRequirement<FMassCharacterClientVisInitTag>(EMassFragmentPresence::All);
	AddBindingRequirements(EntityQuery);
	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);

	AddBindingRequirements(RebindAllQuery);
	RebindAllQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	RebindAllQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
	RebindAllQuery.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);

	ProcessorRequirements.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
	ProcessorRequirements.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterVisInitProcessor::AddBindingRequirements(FMassFragmentRequirements& Requirements)
{
	Requirements.AddRequirement<FMassCharacterVisualizationFragment>(EMassFragmentAccess::ReadWrite);
	Requirements.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadWrite);
	Requirements.AddConstSharedRequirement<FMassCharacterInstancedVisualizationParameters>();
}

void UMassCharacterVisInitProcessor::RebindBoundEntities(FMassExecutionContext& ChunkContext)
{
	UMassCharacterSubsystem& CharacterSubsystem = ChunkContext.GetMutableSubsystemChecked<UMassCharacterSubsystem>();
	const TArrayView<FMassCharacterVisualizationFragment> VisualizationList =
		ChunkContext.GetMutableFragmentView<FMassCharacterVisualizationFragment>();
	const TArrayView<FMassRepresentationFragment> RepresentationList = ChunkContext.GetMutableFragmentView<FMassRepresentationFragment>();
	const TConstArrayView<FMassNetworkIDFragment> NetIDList = ChunkContext.GetFragmentView<FMassNetworkIDFragment>();

	for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
	{
		FMassCharacterVisualizationFragment& VisualizationFragment = VisualizationList[EntityIt];
		if (!VisualizationFragment.VisualizationHandle.IsValid())
		{
			continue;
		}

		// Both handles reset first. The bind restores the body, from the last key when the current key cannot resolve one.
		FMassRepresentationFragment& Representation = RepresentationList[EntityIt];
		VisualizationFragment.VisualizationHandle = FSkinnedMeshInstanceVisualizationDescHandle();
		VisualizationFragment.AttachmentHandle = FSkinnedMeshInstanceVisualizationDescHandle();
		Representation.SkinnedMeshDescHandle = FSkinnedMeshInstanceVisualizationDescHandle();
		const FMassNetworkIDFragment* const NetID = NetIDList.IsEmpty() ? nullptr : &NetIDList[EntityIt];
		const FMassEntityHandle Entity = ChunkContext.GetEntity(EntityIt);
		const UE::MassCharacters::EBindResult BindResult = CharacterSubsystem.BindVisualization(Entity, VisualizationFragment, Representation, NetID);
		if (BindResult == UE::MassCharacters::EBindResult::AttachmentPending || BindResult == UE::MassCharacters::EBindResult::BodyPending)
		{
			ChunkContext.Defer().AddTag<FMassCharacterClientVisInitTag>(Entity);
		}
	}
}

void UMassCharacterVisInitProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	UMassCharacterSubsystem& Subsystem = Context.GetMutableSubsystemChecked<UMassCharacterSubsystem>();
	// Descs register on the visualization component, so tagged entities wait for it with their tags kept.
	if (Subsystem.GetVisualizationComponent() == nullptr)
	{
		return;
	}

	Subsystem.SyncDescCacheWithVisualizationComponent(*Subsystem.GetVisualizationComponent());
	if (Subsystem.IsRebindAllPending())
	{
		RebindAllQuery.ForEachEntityChunk(Context, &UMassCharacterVisInitProcessor::RebindBoundEntities);
		Subsystem.ClearRebindAllPending();
	}

	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		UMassCharacterSubsystem& CharacterSubsystem = ChunkContext.GetMutableSubsystemChecked<UMassCharacterSubsystem>();
		const TArrayView<FMassCharacterVisualizationFragment> VisualizationList =
			ChunkContext.GetMutableFragmentView<FMassCharacterVisualizationFragment>();
		const TArrayView<FMassRepresentationFragment> RepresentationList = ChunkContext.GetMutableFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = ChunkContext.GetFragmentView<FMassNetworkIDFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassEntityHandle Entity = ChunkContext.GetEntity(EntityIt);
			FMassCharacterVisualizationFragment& VisualizationFragment = VisualizationList[EntityIt];
			const FMassNetworkIDFragment* const NetID = NetIDList.IsEmpty() ? nullptr : &NetIDList[EntityIt];

			// Pending bodies and attachments retain the tag until their descriptions are ready.
			const UE::MassCharacters::EBindResult BindResult = CharacterSubsystem.BindVisualization(Entity, VisualizationFragment, RepresentationList[EntityIt], NetID);
			if (BindResult != UE::MassCharacters::EBindResult::AttachmentPending && BindResult != UE::MassCharacters::EBindResult::BodyPending)
			{
				ChunkContext.Defer().RemoveTag<FMassCharacterClientVisInitTag>(Entity);
			}

			// Null means no key or one still resolving. The next reference update tags the entity again.
			UE_CLOGF(VisualizationFragment.VisualizationData.GetKeyData() == nullptr, LogMassCharacters, Verbose,
				"Client entity %d has no resolved visualization object; it keeps its current visualization.",
				Entity.Index);
		}
	});
}

UMassCharacterAttachmentInstanceProcessor::UMassCharacterAttachmentInstanceProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client);
	bAutoRegisterWithProcessingPhases = true;
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Representation;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::VisualizationProcessing);
	// Reads the previous transform and significance before the body pass overwrites them.
	ExecutionOrder.ExecuteBefore.Add(UMassUpdateInstancedSkinnedMeshProcessor::StaticClass()->GetFName());
	bRequiresGameThreadExecution = true;
}

void UMassCharacterAttachmentInstanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	// The body pass's selection, so both descs get the same entities each frame.
	UMassUpdateInstancedSkinnedMeshProcessor::AddEntitySelectionRequirements(EntityQuery, EMassFragmentAccess::ReadOnly,
		EMassFragmentAccess::ReadOnly);
	EntityQuery.AddTagRequirement<FMassCharacterAttachmentsTag>(EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationLODFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterVisualizationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterAttachmentInstanceProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		// The character subsystem owns the attachment descs.
		UMassCharacterSubsystem& CharacterSubsystem = ChunkContext.GetMutableSubsystemChecked<UMassCharacterSubsystem>();
		FMassInstancedSkinnedMeshInfoArrayView SkinnedMeshInfos = CharacterSubsystem.GetMutableInstancedSkinnedMeshInfos();
		const TConstArrayView<FTransformFragment> TransformList = ChunkContext.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FMassRepresentationFragment> RepresentationList = ChunkContext.GetFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassRepresentationLODFragment> LODList = ChunkContext.GetFragmentView<FMassRepresentationLODFragment>();
		const TConstArrayView<FMassCharacterVisualizationFragment> VisualizationList =
			ChunkContext.GetFragmentView<FMassCharacterVisualizationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassRepresentationFragment& Representation = RepresentationList[EntityIt];
			const FSkinnedMeshInstanceVisualizationDescHandle AttachmentHandle = VisualizationList[EntityIt].AttachmentHandle;
			if (Representation.CurrentRepresentation != EMassRepresentationType::SkinnedMeshInstance
				|| !AttachmentHandle.IsValid() || !SkinnedMeshInfos.IsValidIndex(AttachmentHandle.ToIndex()))
			{
				continue;
			}

			// Transforms only, so the attachment desc's per-frame arrays stay free of animation data.
			UMassUpdateInstancedSkinnedMeshProcessor::UpdateMeshTransform(ChunkContext.GetEntity(EntityIt),
				SkinnedMeshInfos[AttachmentHandle.ToIndex()],
				TransformList[EntityIt].GetTransform(),
				Representation.PrevTransform,
				LODList[EntityIt].LODSignificance,
				Representation.PrevLODSignificance);
		}
	});
}
