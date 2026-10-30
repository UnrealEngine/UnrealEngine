// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Info.h"
#include "Iris/Serialization/NetSerializer.h"
#include "Physics/NetworkPhysicsSnapshotCodec.h"
#include "RewindData.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

#include "NetworkPhysicsSnapshot.generated.h"

class UActorComponent;
class UNetworkPhysicsComponent;
struct FNetworkPhysicsDataHelper;

namespace UE::NetworkPhysics
{
	/** The replicated movement of one object in quantized units: 0.01 uu, 0.01 uu/s, 0.01 of the angular velocity unit, and 16-bit rotation axes */
	struct FSnapshotMovement
	{
		int64 Location[3] = {};
		int64 LinearVelocity[3] = {};
		int64 AngularVelocity[3] = {};
		int64 Rotation[3] = {};
		/** Valid only with bRepAcceleration */
		int64 Acceleration[3] = {};
		int64 ServerFrame = 0;
		int64 ServerPhysicsHandle = INDEX_NONE;
		/** 3 bits, as FRepMovementNetSerializer sends it */
		uint8 TeleportSeq = 0;
		bool bRepPhysics = false;
		bool bSimulatedPhysicSleep = false;
		bool bRepAcceleration = false;
	};

	/** One object in a snapshot. Except for BitCache, a record does not change after the snapshot is built, because baselines share it. */
	struct FSnapshotRecord
	{
		uint32 SlotIndex = 0;
		uint32 TypeId = 0;
		uint8 QuantizationType = 0;
		/** Server only: the parent connection of the object's owner, which does not receive the object's inputs */
		uint32 OwnerConnectionId = 0;
		TUniquePtr<Chaos::FBaseRewindHistory> State;
		TUniquePtr<Chaos::FBaseRewindHistory> Inputs;
		bool bHasMovement = false;
		FSnapshotMovement Movement;
		/** Server only: filled by the first write of the record, under the serialization lock */
		FSnapshotBitCache BitCache;
	};

	/** All objects of one server frame. Reference counted, because the quantized states and the baselines share it. */
	struct FSnapshotPayload : public FRefCountedObject
	{
		TArray<FSnapshotRecord> Records;
		/** The server's fixed physics steps per second, for the movement prediction. 0 when physics does not run at a fixed step. */
		uint32 PhysicsStepsPerSecond = 0;
	};

	/**
	 * Registers a legacy data type for the snapshot, so that a client can decode the type before the object's component
	 * exists. Call it at module startup in every process. StatesTypeName and InputsTypeName are the names of the states
	 * and inputs USTRUCTs without the F prefix, as UScriptStruct::GetName returns them.
	 * For a component that UNetworkPhysicsComponent::CreateInputHistory sets up, pass an empty StatesTypeName and a null StateHelper.
	 * The data types' NetSerialize must work without a package map, and should delta against DeltaSourceData.
	 * With bReplicateMovement the snapshot carries the owner's ReplicatedMovement, and the property is inactive for that actor.
	 */
	ENGINE_API void RegisterSnapshotDataType(const FString& StatesTypeName, const FString& InputsTypeName
		, TUniquePtr<FNetworkPhysicsDataHelper>&& StateHelper, TUniquePtr<FNetworkPhysicsDataHelper>&& InputHelper
		, TFunction<uint8(const UActorComponent*)>&& GetQuantizationType, bool bReplicateMovement);

	/** Call it at module shutdown in the module that registered the type, because the entry holds that module's code */
	ENGINE_API void UnregisterSnapshotDataType(const FString& StatesTypeName, const FString& InputsTypeName);

	/** The type of a states and inputs pair, because two traits can share one states type */
	ENGINE_API uint32 GetSnapshotTypeId(const FString& StatesTypeName, const FString& InputsTypeName);
	ENGINE_API bool IsSnapshotDataTypeRegistered(uint32 TypeId);
	ENGINE_API bool IsSnapshotReplicatingMovement(uint32 TypeId);

	/** np2.Snapshot.Enable */
	ENGINE_API bool IsSnapshotEnabled();

#if WITH_DEV_AUTOMATION_TESTS
	namespace Private
	{
		/**
		 * Test access: writes the snapshot for ConnectionId, or reads one. Base is the baseline, or null for a full write.
		 * Ar must be an FNetBitWriter or an FNetBitReader.
		 */
		ENGINE_API bool SerializeSnapshotForTest(FArchive& Ar, FSnapshotPayload& Payload, FSnapshotPayload* Base, uint32 ConnectionId);
	}
#endif
}

/** The network physics data of every registered object for one server frame */
USTRUCT()
struct FNetworkPhysicsSnapshot
{
	GENERATED_BODY()

	TRefCountPtr<UE::NetworkPhysics::FSnapshotPayload> Payload;
};

USTRUCT()
struct FNetworkPhysicsSnapshotNetSerializerConfig : public FNetSerializerConfig
{
	GENERATED_BODY()
};

namespace UE::Net
{
	UE_NET_DECLARE_SERIALIZER(FNetworkPhysicsSnapshotNetSerializer, ENGINE_API);
}

/**
 * Replicates the state, movement and inputs of every registered network physics component as one Iris object per world.
 * Iris delta compresses the snapshot against each connection's acknowledged baseline.
 */
UCLASS(Transient, NotBlueprintable, NotPlaceable)
class ANetworkPhysicsSnapshotReplicator : public AInfo
{
	GENERATED_BODY()

public:
	ANetworkPhysicsSnapshotReplicator(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Server only. The replicator of the world, which is spawned on first use. */
	static ANetworkPhysicsSnapshotReplicator* FindOrSpawn(UWorld* World);

	/** The serialized record count is limited, so an object past this many slots keeps the per component properties */
	static constexpr int32 MaxSlots = 64;

	/** Returns false when all slots are in use */
	bool AddComponent(UNetworkPhysicsComponent* Component);

protected:
	virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams& Params) override;

private:
	UFUNCTION()
	void OnRep_Snapshot();

	void BuildSnapshot();

	UPROPERTY(ReplicatedUsing = OnRep_Snapshot)
	FNetworkPhysicsSnapshot Snapshot;

	UPROPERTY(Replicated)
	TArray<TObjectPtr<UNetworkPhysicsComponent>> Slots;
};
