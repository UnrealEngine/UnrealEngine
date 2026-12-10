// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InstanceDataTypes.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "MassCharacterAttachmentTypes.h"
#include "MassCharacterTypes.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "MassSkinnedMeshRepresentationTypes.h"

#include "MassCharacterFragments.generated.h"

class UMassCharacterSignificanceHandler;
class UMassCharacterAnimationHandler;
class UMassCharacterGridFilter;
class UMassCharacterVisualizationHandler;

/** Server-authoritative transform the client interpolation converges toward. FMassCharacterTransformNetSerializer
 *  quantizes ReplicatedLocation/ReplicatedYaw/ReplicatedVelocity onto the wire. Each interpolation trait adds its own
 *  working state fragment, and its processor reads this one to produce FTransformFragment. */
USTRUCT()
struct FMassCharacterReplicatedTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	// Server-authoritative location the interpolation converges toward. On the wire.
	UPROPERTY(Transient)
	FVector ReplicatedLocation = FVector::ZeroVector;

	// Server-authoritative velocity (cm/s) the client uses to extrapolate between updates. On the wire.
	UPROPERTY(Transient)
	FVector ReplicatedVelocity = FVector::ZeroVector;

	// Server-authoritative yaw (degrees) the interpolation converges toward. On the wire.
	UPROPERTY(Transient)
	float ReplicatedYaw = 0.f;
};

/** Working state of UMassCharacterSmoothReplicationTransformProcessor. UMassCharacterInterpolationTrait adds it everywhere
 *  except dedicated servers, where that processor does not run. */
USTRUCT()
struct FMassCharacterSmoothInterpTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	// NotReplicated keeps these POD fields out of the MassIrisReplication schema on listen servers.
	UPROPERTY(Transient, NotReplicated)
	FVector ExtrapolatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient, NotReplicated)
	FVector TargetInterpolatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient, NotReplicated)
	float LastMoveSpeed = 0.0f;

	UPROPERTY(Transient, NotReplicated)
	FTransform CurrentInterpolatedTransform = FTransform::Identity;

	UPROPERTY(Transient, NotReplicated)
	FVector LocalVelocity = FVector::ZeroVector;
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

	static constexpr int32 MaxSnapshots = 8;
	FReplicatedTransformSnapshot Snapshots[MaxSnapshots];

	// All members are client-side interpolation working state, reconstructed locally each frame.
	// NotReplicated keeps them out of the MassIrisReplication schema (the fields are POD, so without
	// it they would be auto-included on the wire).
	UPROPERTY(Transient, NotReplicated)
	int32 SnapshotCount = 0;

	UPROPERTY(Transient, NotReplicated)
	int32 WriteIndex = 0;

	UPROPERTY(Transient, NotReplicated)
	FVector LastProcessedReplicatedLocation = FVector::ZeroVector;

	UPROPERTY(Transient, NotReplicated)
	float LastProcessedReplicatedYaw = 0.f;

	UPROPERTY(Transient, NotReplicated)
	FVector LastProcessedReplicatedVelocity = FVector::ZeroVector;

	UPROPERTY(Transient, NotReplicated)
	FVector LocalVelocity = FVector::ZeroVector;

	// Internal rotation state used as the lerp source. Prevents external modifications
	// to FTransformFragment (e.g. animation facing offsets) from compounding.
	UPROPERTY(Transient, NotReplicated)
	FQuat CurrentRotation = FQuat::Identity;

	UPROPERTY(Transient, NotReplicated)
	bool bIsExtrapolating = false;

	UPROPERTY(Transient, NotReplicated)
	bool bInitialized = false;

	// Per-entity adaptive buffer delay (seconds). Only used when adaptive delay is enabled.
	UPROPERTY(Transient, NotReplicated)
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

	/**
	 * Pushes a new snapshot while keeping RenderTime inside the buffer. When the oldest snapshot is still needed
	 * to bracket RenderTime, a full buffer replaces its newest snapshot.
	 */
	void PushSnapshot(const FReplicatedTransformSnapshot& Snapshot, const double RenderTime)
	{
		if (SnapshotCount == MaxSnapshots && GetSnapshot(1).ReceiveTime > RenderTime)
		{
			Snapshots[(WriteIndex + MaxSnapshots - 1) % MaxSnapshots] = Snapshot;
			return;
		}
		PushSnapshot(Snapshot);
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

	/** Samples the buffer at RenderTime. Iterates newest-first for the common case. Returns false if the buffer is empty. */
	bool SampleAtTime(double RenderTime, FVector& OutLocation, float& OutYaw, FVector& OutVelocity) const
	{
		if (SnapshotCount == 0)
		{
			return false;
		}

		const FReplicatedTransformSnapshot& Oldest = GetSnapshot(0);
		const FReplicatedTransformSnapshot& Newest = GetSnapshot(SnapshotCount - 1);

		if (RenderTime <= Oldest.ReceiveTime)
		{
			// The position holds at the oldest snapshot until render time reaches it.
			OutLocation = Oldest.Location;
			OutYaw = Oldest.Yaw;
			OutVelocity = FVector::ZeroVector;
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
				OutVelocity = FMath::Lerp(Prev.Velocity, Next.Velocity, Alpha);
				return true;
			}
		}

		// Past the newest snapshot (handled as extrapolation by the processor)
		OutLocation = Newest.Location;
		OutYaw = Newest.Yaw;
		OutVelocity = Newest.Velocity;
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

	// Replicated object reference the client builds the ISKM desc from. A new key rebinds the entity, and a null key keeps the current bind.
	// Every desc an entity can bind must share the animation provider its selector picks indices from.
	UPROPERTY(Transient)
	FMassCharacterVisualizationKey VisualizationData;

	UPROPERTY(Transient, NotReplicated)
	FSkinnedMeshInstanceVisualizationDescHandle VisualizationHandle;

	// Client only. Meshes attached to the key's body, applied by UMassCharacterSubsystem::BindVisualization after game code writes it.
	UPROPERTY(Transient, NotReplicated)
	FMassCharacterAttachmentSetId AttachmentSetId;

	// Client only. The attachment set's desc, attached to the body desc in VisualizationHandle. Invalid without a usable set.
	FSkinnedMeshInstanceVisualizationDescHandle AttachmentHandle;

	// Client only. The key and set the handles were bound for. Plain members, outside reflection and so outside the replication schema.
	// The subsystem keeps every bound key loaded, so the pointer stays unique to its object.
	const UObject* BoundKey = nullptr;
	FMassCharacterAttachmentSetId BoundSetId;
	bool bBoundToBodyFallback = false;
};

template<>
struct TMassFragmentTraits<FMassCharacterVisualizationFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/**
 * Client only. Marks an entity whose replicated visualization key still needs binding to its ISKM desc.
 * Client templates carry it, and a later reference update adds it back.
 */
USTRUCT()
struct FMassCharacterClientVisInitTag : public FMassTag
{
	GENERATED_BODY()
};

/** Marks entities whose game code binds attachment sets. UMassCharacterAttachmentInstanceProcessor only places attachments for these. */
USTRUCT()
struct FMassCharacterAttachmentsTag : public FMassTag
{
	GENERATED_BODY()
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
	/** Stands in for "no owning client connection". Deliberately not UE::Net::InvalidConnectionId,
	 *  which is 0 and would compare equal to a viewer entry keyed 0, making every unowned entity
	 *  look like that viewer's own pawn. */
	static constexpr uint32 NoOwningConnectionId = MAX_uint32;

	uint32 OwningConnectionId = NoOwningConnectionId;
	TMap<uint32 /*ClientConnectionId*/, double> PawnSpawnTime;

	// Owner capsule (cm), captured at registration. Drives Z lift and angular-size compensation.
	float CapsuleHalfHeight = 0.f;
	float CapsuleRadius = 0.f;

	// Server only. While set, every connection keeps its current pawn replication decision. The holder sets it every
	// tick and clears it when done; the filter clears it only on a full connection reset.
	bool bReplicationLocked = false;

	// Calculated for this frame (server-only significance input); NotReplicated keeps it off the MassIris wire.
	UPROPERTY(Transient, NotReplicated)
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
	UPROPERTY(Transient)
	FName CVarPrefix;

	// When true, an opted-in client config is required for selective filtering; otherwise this
	// archetype force-replicates every entity to that connection (bypass mode).
	UPROPERTY(Transient)
	bool bRequiresClientOptIn = false;
};


