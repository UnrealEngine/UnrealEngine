// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InstanceDataTypes.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "MassCharacterTypes.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MassSkinnedMeshRepresentationTypes.h"

#include "MassCharacterFragments.generated.h"

class UMassCharacterSignificanceHandler;
class UMassCharacterAnimationHandler;
class UMassCharacterGridFilter;
class UMassCharacterVisualizationHandler;

/** Stores the last server-authoritative transform received via replication.
 *  Written by the client bubble handler. Read by UMassCharacterSmoothReplicationTransformProcessor
 *  to drive smooth interpolation of FTransformFragment. */
USTRUCT()
struct FMassCharacterReplicatedTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FVector ReplicatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient)
	FVector ExtrapolatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient)
	FVector TargetInterpolatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient)
	float LastMoveSpeed = 0.0f;
	
	UPROPERTY(Transient)
	FTransform CurrentInterpolatedTransform = FTransform::Identity;

	UPROPERTY(Transient)
	FVector LocalVelocity = FVector::ZeroVector;

	UPROPERTY(Transient)
	float ReplicatedYaw = 0.f; // degrees
};

USTRUCT()
struct FMassCharacterInterpolationParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	FMassCharacterInterpolationParameters() = default;

	// These mirror the ones in UMassCharacterInterpolationTrait
	UPROPERTY(Transient)
	float ExtrapolatedPositionLerpSpeed = 0.0f;

	UPROPERTY(Transient)
	float ChaseSpeedMultiplier = 0.0f;

	UPROPERTY(Transient)
	float RotationLerpSpeed = 0.0f;

	UPROPERTY(Transient)
	bool bOrientTowardMovement = false;
};

/** A single timestamped snapshot of replicated transform data, stored in
 *  FMassCharacterBufferedInterpTransformFragment's ring buffer. */
struct FReplicatedTransformSnapshot
{
	FVector Location = FVector::ZeroVector;
	float Yaw = 0.f;
	FVector Velocity = FVector::ZeroVector;
	double ReceiveTime = 0.0;
};

/** Working state for the buffered interpolation processor. Maintains a small ring
 *  buffer of replicated snapshots so we can interpolate between known-good positions
 *  instead of always extrapolating. */
USTRUCT()
struct FMassCharacterBufferedInterpTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	static constexpr int32 MaxSnapshots = 4;
	FReplicatedTransformSnapshot Snapshots[MaxSnapshots];

	UPROPERTY(Transient)
	int32 SnapshotCount = 0;

	UPROPERTY(Transient)
	int32 WriteIndex = 0;

	UPROPERTY(Transient)
	FVector LastProcessedReplicatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient)
	float LastProcessedReplicatedYaw = 0.f;

	UPROPERTY(Transient)
	FVector LocalVelocity = FVector::ZeroVector;

	// Internal rotation state used as the lerp source. Prevents external modifications
	// to FTransformFragment (e.g. animation facing offsets) from compounding.
	UPROPERTY(Transient)
	FQuat CurrentRotation = FQuat::Identity;

	UPROPERTY(Transient)
	bool bIsExtrapolating = false;

	UPROPERTY(Transient)
	bool bInitialized = false;

	// Per-entity adaptive buffer delay (seconds). Only used when adaptive delay is enabled.
	UPROPERTY(Transient)
	float AdaptiveDelay = 0.f;

	// Threshold (cm) beyond which a position change is treated as a teleport.
	static constexpr float TeleportThresholdSq = 500.f * 500.f;

	/** Pushes a new snapshot into the ring buffer. */
	void PushSnapshot(const FReplicatedTransformSnapshot& Snapshot)
	{
		Snapshots[WriteIndex] = Snapshot;
		WriteIndex = (WriteIndex + 1) % MaxSnapshots;
		SnapshotCount = FMath::Min(SnapshotCount + 1, MaxSnapshots);
	}

	/** Flushes all snapshots and resets buffer state. */
	void FlushBuffer()
	{
		SnapshotCount = 0;
		WriteIndex = 0;
		bIsExtrapolating = false;
	}

	/** Returns the snapshot at logical index Idx (0 = oldest). */
	const FReplicatedTransformSnapshot& GetSnapshot(int32 Idx) const
	{
		const int32 Base = (SnapshotCount == MaxSnapshots) ? WriteIndex : 0;
		return Snapshots[(Base + Idx) % MaxSnapshots];
	}

	/** Sample the buffer at a given render time. Returns interpolated location and yaw.
	 *  Iterates newest-first for the common case. Returns false if the buffer is empty. */
	bool SampleAtTime(double RenderTime, FVector& OutLocation, float& OutYaw) const
	{
		if (SnapshotCount == 0)
		{
			return false;
		}

		const FReplicatedTransformSnapshot& Oldest = GetSnapshot(0);
		const FReplicatedTransformSnapshot& Newest = GetSnapshot(SnapshotCount - 1);

		if (RenderTime <= Oldest.ReceiveTime)
		{
			OutLocation = Oldest.Location;
			OutYaw = Oldest.Yaw;
			return true;
		}

		// Iterate newest pair first (common case: RenderTime near the newest end)
		for (int32 Idx = SnapshotCount - 2; Idx >= 0; --Idx)
		{
			const FReplicatedTransformSnapshot& Prev = GetSnapshot(Idx);
			const FReplicatedTransformSnapshot& Next = GetSnapshot(Idx + 1);

			if (RenderTime >= Prev.ReceiveTime && RenderTime <= Next.ReceiveTime)
			{
				const double Span = Next.ReceiveTime - Prev.ReceiveTime;
				const float Alpha = (Span > UE_DOUBLE_SMALL_NUMBER)
					? static_cast<float>((RenderTime - Prev.ReceiveTime) / Span)
					: 0.f;

				OutLocation = FMath::Lerp(Prev.Location, Next.Location, Alpha);
				const float DeltaYaw = FMath::FindDeltaAngleDegrees(Prev.Yaw, Next.Yaw);
				OutYaw = Prev.Yaw + DeltaYaw * Alpha;
				return true;
			}
		}

		// Past the newest snapshot (handled as extrapolation by the processor)
		OutLocation = Newest.Location;
		OutYaw = Newest.Yaw;
		return true;
	}
};

/** Shared parameters for the buffered interpolation processor.
 *  Configured per-archetype via UMassCharacterBufferedInterpTrait. */
USTRUCT()
struct FMassCharacterBufferedInterpParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	float BufferDelay = 0.1f;

	UPROPERTY(Transient)
	float MaxExtrapolationTime = 0.2f;

	UPROPERTY(Transient)
	float RotationLerpSpeed = 5.f;

	UPROPERTY(Transient)
	bool bOrientTowardMovement = false;

	// When true, each entity's buffer delay adapts to network conditions.
	// Grows toward AdaptiveDelayMax when extrapolating, shrinks toward BufferDelay when stable.
	UPROPERTY(Transient)
	bool bAdaptiveBufferDelay = false;

	UPROPERTY(Transient)
	float AdaptiveDelayMax = 0.25f;

	// How fast (seconds per second) the delay grows when extrapolating
	UPROPERTY(Transient)
	float AdaptiveGrowRate = 0.5f;

	// How fast (seconds per second) the delay shrinks when interpolating normally
	UPROPERTY(Transient)
	float AdaptiveShrinkRate = 0.1f;
};

USTRUCT()
struct FMassCharacterInstancedAnimationFragment : public FMassFragment
{
	GENERATED_BODY()

	/** AutoPlay sequence index - always consumed on ISKM layer 0. */
	UPROPERTY(Transient)
	uint8 AnimationIndex = 0;

	/** BlendSpace layers - each entry targets an ISKM layer via LayerIndex. */
	UPROPERTY(Transient)
	TArray<FMassBlendSpaceLayerData> BlendSpaceLayers;

	/** Manual layers - each entry targets an ISKM layer via LayerIndex. */
	UPROPERTY(Transient)
	TArray<FMassManualLayerData> ManualLayers;
};

template<>
struct TMassFragmentTraits<FMassCharacterInstancedAnimationFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

USTRUCT()
struct FMassCharacterVisualizationFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FMassCharacterVisualizationKey VisualizationData;

	UPROPERTY(Transient)
	FSkinnedMeshInstanceVisualizationDescHandle VisualizationHandle;
};

template<>
struct TMassFragmentTraits<FMassCharacterVisualizationFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

USTRUCT()
struct FMassCharacterInstancedVisualizationParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	FMassCharacterInstancedVisualizationParameters() = default;
	
	UPROPERTY(Transient)
	TWeakObjectPtr<UMassCharacterVisualizationHandler> VisualizationLookupObject;

	UPROPERTY(Transient)
	float TimeToInterpolateTowardPawnSeconds = 0.0f;

	UPROPERTY(Transient)
	FTransform LocalVisualizationTransform = FTransform::Identity;
};

USTRUCT()
struct FMassCharacterInstancedAnimationParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	FMassCharacterInstancedAnimationParameters() = default;
	
	UPROPERTY(Transient)
	TWeakObjectPtr<UMassCharacterAnimationHandler> AnimationSelectorObject;
};

USTRUCT()
struct FMassCharacterPawnReplicationFilterFragment : public FMassFragment
{
	GENERATED_BODY()

	FMassCharacterPawnReplicationFilterFragment() = default;
	bool IsValid() const { return NetRefHandle.IsValid(); }
	
	UE::Net::FNetRefHandle NetRefHandle = UE::Net::FNetRefHandle();
	uint32 OwningConnectionId = 0;
	TMap<uint32 /*ClientConnectionId*/, double> PawnSpawnTime;

	// Owner capsule (cm), captured at registration. Drives Z lift and angular-size compensation.
	float CapsuleHalfHeight = 0.f;
	float CapsuleRadius = 0.f;

	// Calculated for this frame
	UPROPERTY(Transient)
	float EntitySignificance = 0.0f;
};

template<>
struct TMassFragmentTraits<FMassCharacterPawnReplicationFilterFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

USTRUCT()
struct FMassCharacterPawnReplicationFilterSharedFragment : public FMassSharedFragment
{
	GENERATED_BODY()

	FMassCharacterPawnReplicationFilterSharedFragment() = default;

	// These mirror the ones in UMassCharacterSelectivePawnReplicationTrait

	UPROPERTY(Transient)
	uint32 MinPawnsPerClient = 1;

	UPROPERTY(Transient)
	uint32 MaxPawnsPerClient = 1;

	UPROPERTY(Transient)
	float MinReplicatedTimeSeconds = 0;

	UPROPERTY(Transient)
	uint32 ProximityReplicateCount = 0;

	UPROPERTY(Transient)
	float ProximityReplicateDistance = 0.f;

	UPROPERTY(Transient)
	TWeakObjectPtr<UMassCharacterSignificanceHandler> SignificanceCalculator;

	// Cvar prefix bound to this archetype. Used by the replication filter processor to look up
	// per-client overrides via UMassCharacterSubsystem::TryGetClientConfig.
	FName CVarPrefix;

	// When true, an opted-in client config is required for selective filtering; otherwise this
	// archetype force-replicates every entity to that connection (bypass mode).
	bool bRequiresClientOptIn = false;
};


