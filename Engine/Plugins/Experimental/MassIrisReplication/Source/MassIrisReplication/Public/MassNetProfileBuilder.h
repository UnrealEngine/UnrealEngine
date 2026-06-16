// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassNetProfile.h"
#include "Containers/Set.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

#define UE_API MASSIRISREPLICATION_API

struct FMassArchetypeCompositionDescriptor;
class UMassIrisReplicationSettings;

/**
 * Parsed, lookup-ready form of UMassIrisReplicationSettings's exclusion lists, consulted by the profile
 * builder to classify each fragment / property into one of three buckets: excluded (dropped),
 * ReplicateOnce (initial-only creation-header blob), or per-frame (default).
 *
 * Two keying schemes, by necessity:
 *  - Whole-fragment exclusion (ExcludedFragments) is type-picked, so it is keyed by the
 *    module-qualified UScriptStruct::GetPathName() - no short-name collisions, matching ComputeSchemaId.
 *  - The per-property maps are parsed from INI strings where the path cannot be known, so they are
 *    keyed by the prefix-less FProperty/UScriptStruct GetName(). To accept both authored forms without
 *    a load-order dependency, the parser registers BOTH the prefixed and prefix-less keys for each
 *    fragment name (a map may hold "FTransformFragment" AND "TransformFragment"); the real fragment's
 *    GetName() selects the matching key at scan time. See FragmentNameCandidates.
 *
 * Build once and reuse: BuildFromComposition runs lazily once per unique archetype and caches the
 * result by SchemaId, so GetProjectDefault() is consulted O(unique-archetypes) per session, never
 * per-frame. Single-threaded use (game thread): the registration processor and the client
 * net-receive instantiation are both GT-only.
 */
struct FMassNetReplicationExclusions
{
	/** Fragment types to drop entirely (type-picked), keyed by module-qualified GetPathName() to avoid
	 *  short-name collisions across modules - matching ComputeSchemaId. */
	TSet<FName> ExcludedFragments;

	/** FragmentName -> {PropertyName} to drop (additive to CPF_RepSkip). */
	TMap<FName, TSet<FName>> ExcludedPropsByFragment;

	/** FragmentName -> {PropertyName} to ship once in the creation header. */
	TMap<FName, TSet<FName>> ReplicateOnceByFragment;

	bool IsEmpty() const
	{
		return ExcludedFragments.IsEmpty() && ExcludedPropsByFragment.IsEmpty() && ReplicateOnceByFragment.IsEmpty();
	}

	/** True if the whole fragment (by GetPathName()) is excluded. */
	UE_API bool IsFragmentExcluded(const UScriptStruct* FragmentType) const;

	/** True if Fragment::Property is in the per-property exclusion list. */
	UE_API bool IsPropertyExcluded(const UScriptStruct* FragmentType, const FProperty* Property) const;

	/** True if Fragment::Property is in the ReplicateOnce list. */
	UE_API bool IsPropertyReplicateOnce(const UScriptStruct* FragmentType, const FProperty* Property) const;

	/**
	 * Pure parse from settings (no globals) - unit-testable. Registers both the prefixed and
	 * prefix-less form of each authored fragment name as keys, and logs a Warning for any authored
	 * fragment name whose candidate keys match no loaded UScriptStruct at parse time.
	 */
	static UE_API FMassNetReplicationExclusions Parse(const UMassIrisReplicationSettings& Settings);

	/**
	 * Process-wide snapshot built from the settings CDO on first use and cached. Game-thread only.
	 * Mid-session INI edits are not picked up (the profile cache is also keyed by SchemaId and not
	 * rebuilt) - this matches every other replication-layout-affecting setting.
	 */
	static UE_API const FMassNetReplicationExclusions& GetProjectDefault();
};

/**
 * Builds FMassNetReplicationProfile from an archetype's fragment composition.
 * Scans each fragment's UPROPERTYs via TFieldIterator, includes POD properties without
 * CPF_RepSkip. Non-POD types are excluded because the sync processor copies via raw
 * FMemory::Memcpy into flat staging buffers.
 *
 * Called LAZILY at first entity encounter, not during BuildTemplate (trait ordering is undefined).
 *
 * Endianness contract:
 *   The POD fast-path memcpys field bytes into a flat slot. Wire transport is endian-agnostic
 *   (Iris ships the staging buffer as TArray<uint8> via per-element WriteBits(value, 8)), but
 *   the bytes inside that buffer are native-endian, so identical endianness on server and
 *   client is required for FVector/FQuat/int/float/etc. to round-trip correctly. This is
 *   enforced by a static_assert(PLATFORM_LITTLE_ENDIAN == 1) in MassIrisReplicationModule.cpp.
 *   Mixed-endian deployments must route through the per-fragment custom-serializer hook.
 *   Iris's own UObject property path bit-packs each property and does not make this assumption.
 */
class FMassNetProfileBuilder
{
public:
	/**
	 * Build a profile from an archetype's composition descriptor.
	 * @param Exclusions classifier consulted for whole-fragment exclusion and per-property
	 *        classification. Defaults to the project snapshot; an explicit instance is accepted so
	 *        unit tests can exercise whole-fragment exclusion without touching global INI state.
	 * @return Profile with all replicated fields, or nullptr if no fields found.
	 */
	static UE_API TSharedPtr<FMassNetReplicationProfile> BuildFromComposition(
		const FMassArchetypeCompositionDescriptor& Composition
		, const FMassNetReplicationExclusions& Exclusions = FMassNetReplicationExclusions::GetProjectDefault());

	/**
	 * Scan a single fragment type for replicated properties.
	 * @param Exclusions classifier consulted per property to route a field into the per-frame set,
	 *        the initial-only (ReplicateOnce) set, or drop it (per-property NotReplicated). Defaults
	 *        to the project snapshot so existing zero-arg call sites are unchanged.
	 */
	static UE_API FMassNetFragmentFieldDesc ScanFragment(const UScriptStruct* FragmentType
		, const FMassNetReplicationExclusions& Exclusions = FMassNetReplicationExclusions::GetProjectDefault());

	/** Compute a deterministic SchemaId from the field set. */
	static UE_API FMassNetSchemaId ComputeSchemaId(const TArray<FMassNetFragmentFieldDesc>& Fragments);

	/**
	 *  Build the staging buffer layout (SlotFieldOffsets + SlotSize). Public so the
	 *  client-side profile rebuilder can re-use the same layout logic.
	 *  SIDE EFFECT: sorts Profile.Fragments in place by fragment FName first - this defines the
	 *  deterministic pack/unpack order the sync and apply processors rely on, so it must run
	 *  identically on server and client. Callers must not assume Fragments keeps its prior order. 
	 */
	static UE_API void BuildSlotLayout(FMassNetReplicationProfile& Profile);

	/**
	 * Emit a one-line per-fragment audit log enumerating each replicated UPROPERTY by name,
	 * CPP type, and size (or naming the custom serializer + version tag). Used by both the
	 * server build path (BuildFromComposition) and the client build path
	 * (UMassNetClientSubsystem::BuildClientProfile) so the two sides log symmetric
	 * information.
	 *
	 * The label argument is the "site" string prepended in brackets (e.g., "ProfileBuilder",
	 * "Subsystem").
	 */
	static UE_API void LogReplicatedFragmentSummary(const TCHAR* Label, const UScriptStruct* FragmentType
		, const FMassNetFragmentFieldDesc& Desc);
};

#undef UE_API
