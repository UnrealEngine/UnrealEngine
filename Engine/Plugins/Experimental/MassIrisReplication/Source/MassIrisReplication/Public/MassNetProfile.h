// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassNetTypes.h"
#include "UObject/UnrealType.h"

class UScriptStruct;
class IMassNetFragmentSerializer;

/**
 * Describes one fragment's replication payload.
 *
 * Two modes, mutually exclusive:
 *  - POD fast path: Serializer == nullptr. Properties lists the POD UPROPERTYs;
 *    sync/apply memcpy each one in turn.
 *  - Custom serializer: Serializer != nullptr. Properties is empty. The fragment's
 *    payload is an opaque GetSlotSize()-byte blob produced/consumed by Pack/Unpack.
 */
struct FMassNetFragmentFieldDesc
{
	/** The Mass fragment type. */
	const UScriptStruct* FragmentType = nullptr;

	/**
	 * Properties to replicate via the POD fast path. Empty when Serializer is set.
	 *
	 * These raw FProperty* values are valid only for the lifetime of the owning
	 * UScriptStruct. On editor hot-reload the struct is replaced and these pointers
	 * dangle. UMassNetServerSubsystem / UMassNetClientSubsystem subscribe to
	 * FCoreUObjectDelegates::ReloadCompleteDelegate and flush ProfileRegistry on fire -
	 * but in-flight TSharedPtr copies (held by UMassNetGenericProxy::Profile) still
	 * resolve to this stale FieldDesc. Hot-reload of Mass fragment structs is therefore
	 * a developer flow that requires a server / client restart for correctness; not safe
	 * at runtime in a session.
	 */
	TArray<const FProperty*> Properties;

	/**
	 * ReplicateOnce POD fields: shipped once in the creation header at spawn, never in the
	 * per-frame state slot. Classified by the project replication-exclusion settings, not by an
	 * in-code marker, so they can be designated without editing the fragment. Same lifetime caveat
	 * as Properties (dangle on hot-reload).
	 */
	TArray<const FProperty*> InitialOnlyProperties;

	/** Optional custom serializer; null means use the POD fast path. */
	const IMassNetFragmentSerializer* Serializer = nullptr;

	/**
	 * Sum of the per-frame Properties sizes (POD mode), or Serializer->GetSlotSize() (custom mode).
	 *
	 * INVARIANT: this is the PER-FRAME slot size only and MUST NOT include InitialOnlyProperties
	 * bytes. It is used as the absent-fragment buffer advance in the sync processor and client
	 * apply loops; leaking initial-only bytes into it would silently corrupt every subsequent
	 * fragment's buffer offset. Initial-only bytes live in InitialOnlyFieldSize instead.
	 */
	uint32 TotalFieldSize = 0;

	/** Sum of InitialOnlyProperties sizes (this fragment's contribution to the header blob). */
	uint32 InitialOnlyFieldSize = 0;
};

/**
 * Complete replication profile for a given archetype composition.
 * Auto-generated from fragment UPROPERTY reflection by FMassNetProfileBuilder.
 * Immutable after construction.
 */
struct FMassNetReplicationProfile
{
	/** Deterministic hash of all fragment types + replicated property names. */
	FMassNetSchemaId SchemaId = InvalidMassNetSchemaId;

	/** All fragments that have at least one replicated property. */
	TArray<FMassNetFragmentFieldDesc> Fragments;

	/** Sum of per-frame replicated field sizes across all fragments (excludes initial-only). */
	uint32 TotalReplicatedSize = 0;

	/** Staging buffer layout: cumulative byte offset per field within a flat per-entity slot. */
	TArray<uint32> SlotFieldOffsets;

	/** Total bytes per entity in a staging buffer slot (per-frame fields only). */
	uint32 SlotSize = 0;

	/** Total bytes of the initial-only header blob across all fragments (ReplicateOnce fields). */
	uint32 InitialOnlySize = 0;

	bool IsEmpty() const
	{
		return Fragments.IsEmpty();
	}
};
