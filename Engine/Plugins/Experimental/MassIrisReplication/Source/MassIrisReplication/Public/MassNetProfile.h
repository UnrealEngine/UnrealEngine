// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetTypes.h"
#include "UObject/UnrealType.h"

class UScriptStruct;
class IMassNetFragmentSerializer;

/**
 * One hard object reference inside a fragment, replicated through the proxy's reference array. A struct member made
 * only of references contributes one entry per reference it holds.
 */
struct FMassNetObjectRefField
{
	/** Same hot-reload lifetime caveat as FMassNetFragmentFieldDesc::Properties. */
	const FObjectProperty* Property = nullptr;

	/** Byte offset of the reference from the start of the fragment. */
	uint32 OffsetInFragment = 0;

	/** Dotted member path from the fragment, such as "VisualizationData.KeyData". Hashed into the SchemaId. */
	FString MemberPath;
};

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
	explicit FMassNetFragmentFieldDesc(const UScriptStruct& InFragmentType)
		: FragmentType(&InFragmentType)
	{
	}

	/** The Mass fragment type. Never null: identity and slot layout are derived from separate traversals,
	 *  so a descriptor they disagree about is made unrepresentable rather than detected. */
	const UScriptStruct* FragmentType;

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
	 * ReplicateOnce POD fields: shipped once in the creation header at spawn, never in the per-frame
	 * state slot. Classified by the project replication-exclusion settings or a registry rule, not by an
	 * in-code marker, so they can be designated without editing the fragment. Same lifetime caveat as
	 * Properties (dangle on hot-reload).
	 */
	TArray<const FProperty*> InitialOnlyProperties;

	/** Object references replicated through the proxy's reference array. Empty when Serializer is set. */
	TArray<FMassNetObjectRefField> ObjectRefFields;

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

	/**
	 * True if the descriptor carries anything to send. Only the false direction is decisive: no payload
	 * means the fragment is omitted, but true does not mean it reaches the wire - whole-fragment
	 * exclusion is a separate decision the caller makes before scanning.
	 */
	bool HasPayload() const
	{
		return !Properties.IsEmpty() || !InitialOnlyProperties.IsEmpty() || !ObjectRefFields.IsEmpty() || Serializer != nullptr;
	}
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

	/**
	 * Path names of scope markers that armed a rule for this archetype but carry no payload, so they are
	 * absent from Fragments. Shipped in the creation header because the receiver resolves against the wire
	 * set and could not otherwise know they were present. Not hashed into SchemaId: it is an input to the
	 * classification the SchemaId already describes. Empty on a client-built profile and in the common case.
	 */
	TArray<FName> ExtraScopePaths;

	/** Sum of per-frame replicated field sizes across all fragments (excludes initial-only). */
	uint32 TotalReplicatedSize = 0;

	/** Staging buffer layout: cumulative byte offset per field within a flat per-entity slot. */
	TArray<uint32> SlotFieldOffsets;

	/** Total bytes per entity in a staging buffer slot (per-frame fields only). */
	uint32 SlotSize = 0;

	/** Total bytes of the initial-only header blob across all fragments (ReplicateOnce fields). */
	uint32 InitialOnlySize = 0;

	/** Length of the proxy's reference array: every fragment's ObjectRefFields, in Fragments order. */
	int32 NumObjectRefs = 0;

	bool IsEmpty() const
	{
		return Fragments.IsEmpty();
	}
};
