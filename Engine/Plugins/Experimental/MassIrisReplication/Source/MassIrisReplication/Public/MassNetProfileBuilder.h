// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassNetProfile.h"

#define UE_API MASSIRISREPLICATION_API

struct FMassArchetypeCompositionDescriptor;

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
 *   Mixed-endian deployments must route through the per-fragment custom-serializer hook
 *   (see Docs/CustomerFeedbackProposal.md §1). Iris's own UObject property path bit-packs
 *   each property and does not make this assumption.
 */
class FMassNetProfileBuilder
{
public:
	/**
	 * Build a profile from an archetype's composition descriptor.
	 * @return Profile with all replicated fields, or nullptr if no fields found.
	 */
	static UE_API TSharedPtr<FMassNetReplicationProfile> BuildFromComposition(
		const FMassArchetypeCompositionDescriptor& Composition);

	/** Scan a single fragment type for replicated properties. */
	static UE_API FMassNetFragmentFieldDesc ScanFragment(const UScriptStruct* FragmentType);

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
