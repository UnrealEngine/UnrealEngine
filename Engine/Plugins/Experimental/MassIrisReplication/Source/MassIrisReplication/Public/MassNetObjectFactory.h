// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetTypes.h"
#include "MassCommonTypes.h"
#include "Misc/Guid.h"
#include "Iris/ReplicationSystem/NetObjectFactory.h"
#include "MassNetObjectFactory.generated.h"

#define UE_API MASSIRISREPLICATION_API

class UMassNetServerSubsystem;
class UMassNetClientSubsystem;

namespace UE::Net
{

/**
 * Protocol version baked into every creation header.
 * Bump when the wire format of FMassNetCreationHeader or the post-header byte stream
 * changes in a way an older receiver would mis-deserialize. SchemaId covers fragment-
 * layout drift; this constant covers the header itself.
 */
inline constexpr uint32 MassNetProtocolVersion = 4;

/**
 * Creation header for Mass Iris replication.
 * Packs ProtocolVersion + TemplateId + SchemaId so the client can recreate the entity.
 */
class FMassNetCreationHeader : public FNetObjectCreationHeader
{
public:
	/** Wire-format protocol version (see MassNetProtocolVersion). */
	uint32 ProtocolVersion = MassNetProtocolVersion;

	/** Identifies the MassEntityConfig template for client-side entity creation. */
	uint32 TemplateId = 0;

	/** Schema hash identifying the replication profile (fragment layout). */
	FMassNetSchemaId SchemaId = InvalidMassNetSchemaId;

	/** Fragment type paths for client-side profile reconstruction. */
	TArray<FString> FragmentTypePaths;

	/**
	 * Scope markers that armed a rule on the sender but are absent from FragmentTypePaths, so the receiver
	 * cannot derive them. Resolution input, not payload: the client resolves against FragmentTypePaths plus
	 * these, which is what makes the two ends arm the same rules. Normally empty, since a marker usually
	 * replicates in its own right.
	 */
	TArray<FString> ExtraScopePaths;

	/**
	 * Packed initial-only (ReplicateOnce) field bytes, in fragment-sorted then property-iteration
	 * order. Applied once on the client at spawn.
	 *
	 * Sizing has three cases, distinguished by the client's exact-size gate in PostInstantiation:
	 *  - Normal: sized to the profile's InitialOnlySize and filled with live entity data.
	 *  - Pack abort (mid-pack overrun, see CreateAndFillHeader): emptied via Reset(), so the size no
	 *    longer matches InitialOnlySize and the client REJECTS the apply, leaving spawn defaults.
	 *  - Invalid source entity at pack time: a full-size, all-zero blob is shipped (SetNumZeroed,
	 *    never filled). Its size DOES equal InitialOnlySize, so the client ACCEPTS it and applies the
	 *    zeros over the template-spawn values (see the PostInstantiation NOTE). A ReplicateOnce field
	 *    on a fragment with a meaningful non-zero default therefore lands at zero in this edge case.
	 */
	TArray<uint8> InitialFieldBlob;

	/**
	 * Template ID components for client-side template-based entity spawning.
	 * The client uses FMassEntityTemplateIDFactory to reconstruct a FMassEntityTemplateID
	 * from these raw components and spawn entities via UMassSpawnerSubsystem::SpawnEntities,
	 * which provides the full entity template (all fragments, shared fragments, chunk
	 * fragments, tags) instead of just the replicated fragment types.
	 */
	FGuid TemplateConfigGuid;
	uint32 TemplateFlavorHash = 0;

	/** Server entity's NetID for client-side actor-entity binding via MassAgentComponent. */
	FMassNetworkID EntityNetID;

	UE_API virtual FString ToString() const override;
};

} // namespace UE::Net

/**
 * Iris UNetObjectFactory subclass for Mass replication.
 * Handles Approach 1 (proxy-per-entity) creation.
 *
 * Server: packs TemplateId + SchemaId into creation headers.
 * Client: creates proxy UObject and (eventually) spawns Mass entity from template.
 */
UCLASS(MinimalAPI)
class UMassNetObjectFactory : public UNetObjectFactory
{
	GENERATED_BODY()

public:
	/** Static factory name used for registration. */
	UE_API static FName GetFactoryName();

	// ~UNetObjectFactory interface
	UE_API virtual FInstantiateResult InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* Header) override;

	UE_API virtual void PostInstantiation(const FPostInstantiationContext& Context) override;

	UE_API virtual void DetachedFromReplication(const FDetachContext& Context, const TOptional<FSubObjectDetachContext>& SubObjectContext) override;

	UE_API virtual TOptional<FWorldInfoData> GetWorldInfo(const FWorldInfoContext& Context) const override;

	UE_DEPRECATED_OVERRIDE(5.8, "This method is no longer supported.")
	UE_API virtual float GetPollFrequency(UE::Net::FNetRefHandle RootObjectHandle, UObject* RootObjectInstance) override;

	/**
	 * Fills the per-object replication params Iris reads on the params-less StartReplicatingRootObject
	 * path: world-location update (for the spatial grid filter), the explicit spatial dynamic filter,
	 * per-frame polling (push-model dirtiness), and per-trait static priority. Mirrors the
	 * FRootObjectReplicationParams that UMassNetRegistrationProcessor currently passes inline to the
	 * deprecated overload.
	 */
	UE_API virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) override;

protected:
	// ~UNetObjectFactory interface
	UE_API virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndFillHeader(UE::Net::FNetRefHandle Handle) override;

	UE_API virtual bool SerializeHeader(const UE::Net::FCreationHeaderContext& Context, const UE::Net::FNetObjectCreationHeader* Header) override;

	UE_API virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context) override;

	UE_API virtual void OnInit() override;

private:
	/** Cached server-side subsystem (created on NM_DedicatedServer / NM_ListenServer worlds).
	 *  Read by CreateAndFillHeader. Null on pure NM_Client. */
	UPROPERTY(Transient)
	TObjectPtr<UMassNetServerSubsystem> ServerSubsystem = nullptr;

	/** Cached client-side subsystem (created on NM_Client / NM_ListenServer worlds).
	 *  Read by InstantiateReplicatedObjectFromHeader / PostInstantiation / DetachedFromReplication.
	 *  Null on pure NM_DedicatedServer. */
	UPROPERTY(Transient)
	TObjectPtr<UMassNetClientSubsystem> ClientSubsystem = nullptr;

	/**
	 * Poll frequency (Hz) used for proxies near a viewer, and as the fallback when
	 * the entity lacks distance-to-viewer signal. 0 = poll every frame.
	 */
	static constexpr float DefaultMassNetPollFrequency = 0.0f;

	/** Poll frequency (Hz) for proxies in the mid distance band. */
	static constexpr float MidRateMassNetPollFrequency = 30.0f;

	/** Poll frequency (Hz) for proxies in the far distance band. */
	static constexpr float LowRateMassNetPollFrequency = 10.0f;

	/** Squared distance (cm^2) below which DefaultMassNetPollFrequency applies. */
	static constexpr float NearDistanceSqThreshold = 2000.0f * 2000.0f;

	/** Squared distance (cm^2) below which MidRateMassNetPollFrequency applies (and beyond Near). */
	static constexpr float MidDistanceSqThreshold = 8000.0f * 8000.0f;
};

#undef UE_API
