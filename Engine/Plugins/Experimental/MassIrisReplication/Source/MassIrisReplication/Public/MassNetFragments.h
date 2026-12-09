// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "MassNetTypes.h"
#include "Misc/Guid.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "MassNetFragments.generated.h"

/**
 * Per-entity replication fragment. Adding this to an entity opts it into replication.
 * All fields are POD - no UObject pointers, no heap-owning types (Mass CFragment requirement).
 */
USTRUCT()
struct FMassNetReplicationFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Index into proxy pool. INDEX_NONE = not yet registered. */
	int32 ProxyPoolIndex = INDEX_NONE;

	/** Schema identifier. Set lazily at first entity encounter. 0 = not yet resolved. */
	FMassNetSchemaId SchemaId = InvalidMassNetSchemaId;

	/** True if this entity has been registered with Iris via StartReplicatingRootObject. */
	bool bRegisteredWithIris = false;

	/** Which replication approach this entity uses. */
	EMassNetReplicationMode Mode = EMassNetReplicationMode::ProxyPerEntity;

	/**
	 * Iris handle returned by StartReplicatingRootObject. Captured so the deregistration
	 * observer can call the FNetRefHandle overload of StopReplicatingNetObject rather than
	 * the UObject* overload. The UObject* overload races subsystem teardown - if Deinitialize
	 * runs before this observer, the proxy pointer's slot is gone but the Iris handle still
	 * lives. The handle overload closes that window.
	 */
	UE::Net::FNetRefHandle IrisHandle;
};

/** Tag marking an entity as opted into net replication. */
USTRUCT()
struct FMassNetReplicatedTag : public FMassTag
{
	GENERATED_BODY()
};

/**
 * Const shared fragment storing replication configuration for an archetype.
 * The actual profile data lives in the sided FMassNetProfileRegistry (on the server side
 * in UMassNetServerSubsystem, mirrored on the client side in UMassNetClientSubsystem),
 * keyed by SchemaId.
 *
 * EVERY member MUST be UPROPERTY(): GetOrCreateConstSharedFragment deduplicates instances by
 * UE::StructUtils::GetStructInstanceCrc32, which serializes only reflected members. A member
 * left non-UPROPERTY is invisible to the CRC, so two traits that differ only in that member
 * would hash identically and silently collapse to the first-cached instance - defeating the
 * per-trait template-ID / Iris-policy flow. (This matches the engine convention; e.g.
 * FMassMovementParameters marks every member UPROPERTY for the same reason.)
 */
USTRUCT()
struct FMassNetSchemaFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	/**
	 * Template GUID from the FMassEntityTemplateID that this entity config produces.
	 * Set by the replication trait during BuildTemplate so the registration processor
	 * can pass it through to the creation header for client-side template-based spawning.
	 *
	 * Replicated once at spawn, but NOT via the ReplicateOnce initial-only blob path:
	 * FMassNetSchemaFragment is a const-shared fragment, which FMassNetProfileBuilder does not
	 * scan (it scans FMassFragmentBitSet only). This GUID is carried by a dedicated field on
	 * FMassNetCreationHeader instead (see CreateAndFillHeader / SerializeHeader).
	 */
	UPROPERTY()
	FGuid TemplateConfigGuid;

	/**
	 * Flavor hash portion of FMassEntityTemplateID.
	 *
	 * Carried by a dedicated FMassNetCreationHeader field, same as TemplateConfigGuid above
	 * (not the ReplicateOnce blob path - const-shared fragments are not scanned by the builder).
	 */
	UPROPERTY()
	uint32 TemplateFlavorHash = 0;

	/**
	 * Per-trait Iris replication policy (cull distance, static priority, prioritizer profile).
	 * Set by UMassNetReplicationTrait::BuildTemplate; read by the registration processor.
	 */
	UPROPERTY()
	FMassNetReplicationConfig ReplicationConfig;
};
