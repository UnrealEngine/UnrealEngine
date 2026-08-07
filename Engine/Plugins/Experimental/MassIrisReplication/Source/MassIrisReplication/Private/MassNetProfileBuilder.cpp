// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetProfileBuilder.h"
#include "MassIrisReplicationSettings.h"
#include "MassNetTypes.h"
#include "MassNetFragmentSerializer.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "UObject/UnrealType.h"

TSharedPtr<FMassNetReplicationProfile> FMassNetProfileBuilder::BuildFromComposition(
	const FMassArchetypeCompositionDescriptor& Composition
	, const FMassNetReplicationExclusions& Exclusions)
{
	const FMassFragmentBitSet FragmentBits = Composition.Get<FMassFragmentBitSet>();

	TArray<const UScriptStruct*> FragmentTypes;
	FragmentBits.ExportTypes(FragmentTypes);

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[ProfileBuilder] BuildFromComposition: %d fragment types in archetype"), FragmentTypes.Num());

	if (FragmentTypes.IsEmpty())
	{
		UE_LOG(LogMassIrisReplication, Warning, TEXT("[ProfileBuilder] No fragment types found in composition."));
		return nullptr;
	}

	TArray<FMassNetFragmentFieldDesc> ReplicatedFragments;
	ReplicatedFragments.Reserve(FragmentTypes.Num());

	// Exclusions is one snapshot for the whole build (passed in; defaults to the project snapshot),
	// so every fragment in this profile is classified against the same INI state.
	for (const UScriptStruct* FragmentType : FragmentTypes)
	{
		// Whole-fragment exclusion (server-only): an excluded fragment never enters the profile, so
		// it is absent from FragmentTypePaths and the client never receives it. Logged distinctly
		// from the no-UPROPERTY-fields path below so the two reasons are not conflated.
		if (Exclusions.IsFragmentExcluded(FragmentType))
		{
			UE_LOG(LogMassIrisReplication, Log
				, TEXT("[ProfileBuilder]   Fragment '%s': excluded by INI (whole-fragment exclusion)")
				, *FragmentType->GetName());
			continue;
		}

		FMassNetFragmentFieldDesc Desc = ScanFragment(FragmentType, Exclusions);
		const bool bHasPayload = Desc.Properties.Num() > 0
			|| Desc.InitialOnlyProperties.Num() > 0
			|| Desc.Serializer != nullptr;
		if (bHasPayload)
		{
			LogReplicatedFragmentSummary(TEXT("ProfileBuilder"), FragmentType, Desc);
			ReplicatedFragments.Add(MoveTemp(Desc));
		}
		else
		{
			// Surface zero-payload fragments at Log level - these are USTRUCTs in the archetype
			// with no UPROPERTY-annotated fields. Includes MassIrisReplication plumbing fragments
			// (FMassNetReplicationFragment, FMassNetSchemaFragment) and any author USTRUCT that
			// the author may have meant to add UPROPERTYs to. Tags live in FMassTagBitSet and
			// never reach this loop, so this branch is not noise from a tag-heavy archetype.
			UE_LOG(LogMassIrisReplication, Log
				, TEXT("[ProfileBuilder]   Fragment '%s': contributes no UPROPERTY fields to the wire")
				, *FragmentType->GetName());
		}
	}

	if (ReplicatedFragments.IsEmpty())
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ProfileBuilder] No fragments with replicated properties found. Profile is empty."));
		return nullptr;
	}

	TSharedPtr<FMassNetReplicationProfile> Profile = MakeShared<FMassNetReplicationProfile>();
	Profile->Fragments = MoveTemp(ReplicatedFragments);
	Profile->SchemaId = ComputeSchemaId(Profile->Fragments);

	uint32 TotalSize = 0;
	for (const FMassNetFragmentFieldDesc& Desc : Profile->Fragments)
	{
		TotalSize += Desc.TotalFieldSize;
	}
	Profile->TotalReplicatedSize = TotalSize;

	BuildSlotLayout(*Profile);

	// Reject an over-cap initial-only blob here, at build time, rather than letting it reach the
	// header serializer's checkf. A profile whose ReplicateOnce fields exceed the wire cap is
	// unrepresentable: shipping it would checkf-crash the server in Dev and, with checkf compiled
	// out in Shipping, ship a length the client's cap-check rejects - making the entity permanently
	// unreplicable. Failing the build returns null, which the registration path already handles as
	// "this archetype does not replicate", surfaced loudly here.
	if (Profile->InitialOnlySize > UE::MassNetWireLimits::MaxInitialBlobBytes)
	{
		UE_LOG(LogMassIrisReplication, Error
			, TEXT("[ProfileBuilder] Profile SchemaId=0x%08X has %u bytes of ReplicateOnce (initial-only) fields, "
				 "exceeding the wire cap of %u. Profile rejected - reduce the ReplicateOnceProperties set for this "
				 "archetype. No entity of this archetype will replicate.")
			, Profile->SchemaId, Profile->InitialOnlySize, UE::MassNetWireLimits::MaxInitialBlobBytes);
		return nullptr;
	}

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[ProfileBuilder] Built profile: SchemaId=0x%08X, %d fragments, SlotSize=%u bytes, TotalReplicatedSize=%u bytes")
		, Profile->SchemaId, Profile->Fragments.Num(), Profile->SlotSize, Profile->TotalReplicatedSize);

	return Profile;
}

FMassNetFragmentFieldDesc FMassNetProfileBuilder::ScanFragment(const UScriptStruct* FragmentType
	, const FMassNetReplicationExclusions& Exclusions)
{
	FMassNetFragmentFieldDesc Desc;
	Desc.FragmentType = FragmentType;

	if (FragmentType == nullptr)
	{
		return Desc;
	}

	// Custom-serializer path: a fragment that opts into IMassNetFragmentSerializer bypasses
	// the per-property POD scan entirely. The opaque slot's size, layout, and version are
	// declared by the serializer; the profile records only its presence.
	if (const IMassNetFragmentSerializer* CustomSerializer =
		FMassNetFragmentSerializerRegistry::Get().Find(FragmentType))
	{
		Desc.Serializer = CustomSerializer;
		Desc.TotalFieldSize = CustomSerializer->GetSlotSize();
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[ProfileBuilder]     Fragment '%s' uses custom serializer (slot=%u bytes, version=%s).")
			, *FragmentType->GetName(), Desc.TotalFieldSize, *CustomSerializer->GetVersionTag().ToString());

		// Per-property INI lists do not apply to a custom-serialized fragment - its slot is opaque,
		// so individual fields can be neither dropped nor marked ReplicateOnce. Warn (and ignore) if
		// the config names such a property, so the author learns the entry is inert rather than
		// silently mis-believing the field is excluded / shipped-once.
		if (Exclusions.ExcludedPropsByFragment.Contains(FragmentType->GetFName())
			|| Exclusions.ReplicateOnceByFragment.Contains(FragmentType->GetFName()))
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ProfileBuilder]     Fragment '%s' has a custom serializer; per-property INI exclusion / "
					 "ReplicateOnce entries for it are ignored (the serialized slot is opaque). Use whole-fragment "
					 "exclusion (ExcludedFragments) if you want to drop it entirely.")
				, *FragmentType->GetName());
		}
		return Desc;
	}

	uint32 FieldSizeAccum = 0;

	for (TFieldIterator<FProperty> It(FragmentType, EFieldIteratorFlags::IncludeSuper); It; ++It)
	{
		const FProperty* Property = *It;

		if (Property->HasAllPropertyFlags(CPF_RepSkip))
		{
			UE_LOG(LogMassIrisReplication, Verbose
				, TEXT("[ProfileBuilder]     Property '%s::%s' has CPF_RepSkip - excluded")
				, *FragmentType->GetName(), *Property->GetName());
			continue;
		}

		// Editor-only properties exist in editor/PIE builds but are stripped from cooked builds.
		// Including them would make a PIE server and a cooked client scan different field sets and
		// compute different SchemaIds, hard-rejecting each other. Skip them so the schema is identical
		// across build configurations.
		if (Property->IsEditorOnlyProperty())
		{
			UE_LOG(LogMassIrisReplication, Verbose
				, TEXT("[ProfileBuilder]     Property '%s::%s' is editor-only - excluded")
				, *FragmentType->GetName(), *Property->GetName());
			continue;
		}

		// Per-property NotReplicated (INI): additive to CPF_RepSkip, reaches engine fragments the
		// licensee cannot annotate. Load-bearing on the client: both sides run the same scan with the
		// same exclusions snapshot, so dropping the same property keeps the SchemaId in agreement.
		if (Exclusions.IsPropertyExcluded(FragmentType, Property))
		{
			UE_LOG(LogMassIrisReplication, Verbose
				, TEXT("[ProfileBuilder]     Property '%s::%s' excluded (INI)")
				, *FragmentType->GetName(), *Property->GetName());
			continue;
		}

		// Only include properties safe for raw FMemory::Memcpy into flat staging buffers.
		// CPF_IsPlainOldData is set via TIsPODType<T>::Value (see Class.h TCppStructOps) -
		// covers FVector, FTransform, FQuat, FName, all numeric/enum types.
		// Excludes TArray, FString, TObjectPtr, TMap which have internal heap pointers
		// that corrupt when binary-copied between staging buffers.
		if (!Property->HasAllPropertyFlags(CPF_IsPlainOldData))
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ProfileBuilder]     Property '%s::%s' is NOT plain-old-data (type: %s) - excluded from replication. "
					"Mark UPROPERTY(NotReplicated) to suppress this warning.")
				, *FragmentType->GetName(), *Property->GetName(), *Property->GetCPPType());
			continue;
		}

		// FName passes CPF_IsPlainOldData (TIsPODType), but its value is an FNameEntryId - a
		// per-process index into the global name table. A raw Memcpy ships that index, which
		// resolves to a different (or garbage) name on the receiver. Exclude it explicitly.
		// NOTE: this only catches a top-level FNameProperty; a nested FName inside an
		// otherwise-POD struct member is NOT caught here - same hazard, same remedy: provide
		// a custom IMassNetFragmentSerializer for that fragment.
		if (Property->IsA<FNameProperty>())
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ProfileBuilder]     Property '%s::%s' is an FName - excluded from replication. "
					"FName is a per-process name-table index that resolves to garbage after a raw copy; "
					"provide a custom IMassNetFragmentSerializer to replicate a name.")
				, *FragmentType->GetName(), *Property->GetName());
			continue;
		}

		// ReplicateOnce (INI): partitions a POD field into the initial-only set - shipped once in
		// the creation header at spawn, never in the per-frame state slot. Initial-only bytes go to
		// InitialOnlyFieldSize, never FieldSizeAccum / TotalFieldSize, so the per-frame absent-fragment
		// buffer advance in sync/apply stays correct.
		if (Exclusions.IsPropertyReplicateOnce(FragmentType, Property))
		{
			Desc.InitialOnlyProperties.Add(Property);
			Desc.InitialOnlyFieldSize += static_cast<uint32>(Property->GetSize());
			UE_LOG(LogMassIrisReplication, Verbose
				, TEXT("[ProfileBuilder]     Property '%s::%s' size=%d - INITIAL-ONLY (ReplicateOnce, creation header)")
				, *FragmentType->GetName(), *Property->GetName(), Property->GetSize());
		}
		else
		{
			Desc.Properties.Add(Property);
			FieldSizeAccum += static_cast<uint32>(Property->GetSize());
			UE_LOG(LogMassIrisReplication, Verbose
				, TEXT("[ProfileBuilder]     Property '%s::%s' size=%d - INCLUDED (POD)")
				, *FragmentType->GetName(), *Property->GetName(), Property->GetSize());
		}
	}

	Desc.TotalFieldSize = FieldSizeAccum;
	return Desc;
}

namespace UE::Mass::Net::Private
{
	// Total order over fragment descriptors, shared by ComputeSchemaId (hash order) and
	// BuildSlotLayout (slot byte order). The two MUST agree: ComputeSchemaId is the server<->client
	// handshake key and BuildSlotLayout defines the packed-buffer traversal, so any drift between the
	// orders is a silent wire-format break with no test to catch it. A single comparator makes drift
	// impossible by construction.
	//
	// Primary key is the FName; two distinct fragment types from different modules can share a short
	// FName, and FName::LexicalLess alone would be an unstable tie whose order could differ between
	// server and client (changing the SchemaId and hard-rejecting otherwise-identical builds). Break
	// the tie on the module-qualified GetPathName() - the same key the hash folds in - for a total
	// order. A null FragmentType sorts first deterministically.
	static bool FragmentDescLexicalLess(const FMassNetFragmentFieldDesc& A, const FMassNetFragmentFieldDesc& B)
	{
		const FName NameA = A.FragmentType ? A.FragmentType->GetFName() : NAME_None;
		const FName NameB = B.FragmentType ? B.FragmentType->GetFName() : NAME_None;
		if (NameA != NameB)
		{
			return NameA.LexicalLess(NameB);
		}
		const FString PathA = A.FragmentType ? A.FragmentType->GetPathName() : FString();
		const FString PathB = B.FragmentType ? B.FragmentType->GetPathName() : FString();
		return PathA < PathB;
	}
}

FMassNetSchemaId FMassNetProfileBuilder::ComputeSchemaId(const TArray<FMassNetFragmentFieldDesc>& Fragments)
{
	if (Fragments.IsEmpty())
	{
		return InvalidMassNetSchemaId;
	}

	TArray<int32> SortedIndices;
	SortedIndices.Reserve(Fragments.Num());
	for (int32 Idx = 0; Idx < Fragments.Num(); ++Idx)
	{
		SortedIndices.Add(Idx);
	}

	// Shared comparator with BuildSlotLayout - see UE::Mass::Net::Private::FragmentDescLexicalLess.
	SortedIndices.Sort([&Fragments](const int32 IdxA, const int32 IdxB)
	{
		return UE::Mass::Net::Private::FragmentDescLexicalLess(Fragments[IdxA], Fragments[IdxB]);
	});

	uint32 Hash = 0;

	// Running ordinal folded into the hash per hashed element (each POD FProperty, and each
	// custom-serializer fragment). This makes the SchemaId sensitive to per-field POSITION
	// within the deterministic layout: two builds that disagree on iteration order produce
	// DIFFERENT SchemaIds and fail the handshake, instead of matching SchemaId over a
	// divergent layout. Applied AFTER the name sort, so set-order-invariance is preserved -
	// the same fragment SET supplied in any order still sorts to the same sequence and hashes
	// equal (relied on by FSchemaId_OrderInvariant).
	uint32 Ordinal = 0;

	for (int32 Idx : SortedIndices)
	{
		const FMassNetFragmentFieldDesc& Desc = Fragments[Idx];

		// Hash GetPathName() (module-qualified, /Script/<Module>.<Name>) instead of the
		// short GetName(). Defends against cross-module name collision (e.g. two
		// `FMyFragment` types in different modules).
		const FString PackagePath = Desc.FragmentType->GetPathName();
		Hash = FCrc::StrCrc32(*PackagePath, Hash);

		if (Desc.Serializer)
		{
			// Custom serializer: fold the version tag in so a wire-format bump produces
			// a distinct SchemaId, forcing both sides to re-handshake instead of silently
			// mis-deserializing.
			const FString VersionStr = Desc.Serializer->GetVersionTag().ToString();
			Hash = FCrc::StrCrc32(*VersionStr, Hash);
			Hash = HashCombineFast(Hash, GetTypeHash(Ordinal));
			++Ordinal;
		}
		else
		{
			for (const FProperty* Property : Desc.Properties)
			{
				// Fold CPPType + Size into the per-property hash. CPPType catches type
				// renames (uint32 -> float) at constant size; Size catches size-changing
				// rewrites (uint32 -> uint16) at the same type name.
				const FString PropName = Property->GetName();
				const FString CppType  = Property->GetCPPType();
				const int32   PropSize = Property->GetSize();
				Hash = FCrc::StrCrc32(*PropName, Hash);
				Hash = FCrc::StrCrc32(*CppType,  Hash);
				Hash = HashCombineFast(Hash, GetTypeHash(PropSize));
				Hash = HashCombineFast(Hash, GetTypeHash(Ordinal));
				++Ordinal;
			}

			// Fold the initial-only (ReplicateOnce) fields into the same hash with the Ordinal
			// continuing (not reset), so a server/client disagreement on which fields are
			// initial-only yields a distinct SchemaId (hard reject) rather than a silent mis-apply.
			//
			// A per-field partition discriminator is mixed in so that moving a field between the
			// per-frame and initial-only sets changes the hash. Without it the two loops fold the
			// identical (name, type, size, Ordinal) tuple, so a field at a given Ordinal hashes the
			// same in either set - the partition boundary would be invisible to the SchemaId and a
			// config/non-config skew between server and client would pass the handshake and then
			// mis-align the per-frame buffer.
			//
			// This constant feeds the SchemaId hash: changing its value is a wire-format break
			// (every profile with initial-only fields gets a new SchemaId), so bump
			// MassNetProtocolVersion at the same time if it ever changes.
			static constexpr uint32 InitialOnlyPartitionTag = 0x1U;
			for (const FProperty* Property : Desc.InitialOnlyProperties)
			{
				const FString PropName = Property->GetName();
				const FString CppType  = Property->GetCPPType();
				const int32   PropSize = Property->GetSize();
				Hash = FCrc::StrCrc32(*PropName, Hash);
				Hash = FCrc::StrCrc32(*CppType,  Hash);
				Hash = HashCombineFast(Hash, GetTypeHash(PropSize));
				Hash = HashCombineFast(Hash, GetTypeHash(Ordinal));
				Hash = HashCombineFast(Hash, GetTypeHash(InitialOnlyPartitionTag));
				++Ordinal;
			}
		}
	}

	if (Hash == InvalidMassNetSchemaId)
	{
		Hash = 1;
	}

	return Hash;
}

void FMassNetProfileBuilder::LogReplicatedFragmentSummary(
	const TCHAR* Label
	, const UScriptStruct* FragmentType
	, const FMassNetFragmentFieldDesc& Desc)
{
	if (FragmentType == nullptr)
	{
		return;
	}

	if (Desc.Serializer)
	{
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[%s]   Fragment '%s': custom serializer, slot=%u bytes, version=%s")
			, Label
			, *FragmentType->GetName()
			, Desc.TotalFieldSize
			, *Desc.Serializer->GetVersionTag().ToString());
		return;
	}

	// Build a comma-separated "Name (CPPType, N bytes)" list so the audit log carries the
	// same triple (name, type, size) that ComputeSchemaId folds into the hash - diagnosing
	// a server/client SchemaId mismatch then needs only the log line, no source-grep.
	FString PropertyList;
	for (int32 Idx = 0; Idx < Desc.Properties.Num(); ++Idx)
	{
		if (Idx > 0)
		{
			PropertyList += TEXT(", ");
		}
		const FProperty* Property = Desc.Properties[Idx];
		PropertyList += FString::Printf(TEXT("%s (%s, %d bytes)")
			, *Property->GetName()
			, *Property->GetCPPType()
			, Property->GetSize());
	}

	// Enumerate the initial-only (ReplicateOnce) fields with a [once] tag. These contribute to the
	// SchemaId (see ComputeSchemaId) but live outside the per-frame slot, so the log must list
	// them too or a SchemaId mismatch could not be diagnosed from the log line alone.
	FString InitialOnlyList;
	for (int32 Idx = 0; Idx < Desc.InitialOnlyProperties.Num(); ++Idx)
	{
		if (Idx > 0 || !PropertyList.IsEmpty())
		{
			InitialOnlyList += TEXT(", ");
		}
		const FProperty* Property = Desc.InitialOnlyProperties[Idx];
		InitialOnlyList += FString::Printf(TEXT("%s (%s, %d bytes) [once]")
			, *Property->GetName()
			, *Property->GetCPPType()
			, Property->GetSize());
	}

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[%s]   Fragment '%s': %d UPROPERTY%s on the wire = { %s%s }, total %u bytes (+%u initial-only). "
			 "Mark fields UPROPERTY(NotReplicated) to exclude (UE struct-replication convention).")
		, Label
		, *FragmentType->GetName()
		, Desc.Properties.Num()
		, Desc.Properties.Num() == 1 ? TEXT("") : TEXT("s")
		, *PropertyList
		, *InitialOnlyList
		, Desc.TotalFieldSize
		, Desc.InitialOnlyFieldSize);
}

void FMassNetProfileBuilder::BuildSlotLayout(FMassNetReplicationProfile& Profile)
{
	// Sort fragments by FName before computing slot offsets. ComputeSchemaId already
	// hashes a sorted snapshot, but `Profile.Fragments` itself is otherwise left in the
	// caller's insertion order - so the packed-buffer traversal in the sync/apply
	// processors would depend on an implicit contract "server and client both happen to
	// produce Fragments in the same order". Sorting here makes layout deterministic by
	// construction regardless of either side mutating Fragments post-construction.
	// Shared comparator with ComputeSchemaId - see UE::Mass::Net::Private::FragmentDescLexicalLess.
	// Using the same function on both sides is what guarantees the slot byte order matches the hashed
	// order exactly; they cannot drift.
	Profile.Fragments.Sort([](const FMassNetFragmentFieldDesc& FragA, const FMassNetFragmentFieldDesc& FragB)
	{
		return UE::Mass::Net::Private::FragmentDescLexicalLess(FragA, FragB);
	});

	Profile.SlotFieldOffsets.Reset();
	Profile.SlotSize = 0;

	uint32 CurrentOffset = 0;

	for (const FMassNetFragmentFieldDesc& Desc : Profile.Fragments)
	{
		if (Desc.Serializer)
		{
			// Custom serializer: one offset entry covering the entire opaque slot.
			Profile.SlotFieldOffsets.Add(CurrentOffset);
			CurrentOffset += Desc.TotalFieldSize;
		}
		else
		{
			for (const FProperty* Property : Desc.Properties)
			{
				Profile.SlotFieldOffsets.Add(CurrentOffset);
				CurrentOffset += static_cast<uint32>(Property->GetSize());
			}
		}
	}

	Profile.SlotSize = CurrentOffset;

	// Second pass: sum the initial-only (ReplicateOnce, INI-classified) fields across all fragments
	// into a single contiguous header-blob region. The FName sort above already made the order
	// deterministic; pack/apply recompute per-field offsets inline in the same order.
	//
	// INVARIANT: unlike the per-frame slot, the initial-only blob stores NO per-field offset table -
	// CreateAndFillHeader (pack) and PostInstantiation (apply) both walk Profile.Fragments in this
	// exact order and accumulate offsets on the fly. Correctness therefore depends entirely on both
	// sides having run BuildSlotLayout to produce the identical Fragments order. A future path that
	// constructs a profile WITHOUT calling this (e.g. rehydrating from a cached schema) would
	// misalign the blob with no SchemaId to catch it, since SchemaId hashes field identity, not the
	// blob's byte layout. If such a path is ever added, store explicit initial-only offsets here.
	uint32 InitialOnlyOffset = 0;
	for (const FMassNetFragmentFieldDesc& Desc : Profile.Fragments)
	{
		for (const FProperty* Property : Desc.InitialOnlyProperties)
		{
			InitialOnlyOffset += static_cast<uint32>(Property->GetSize());
		}
	}
	Profile.InitialOnlySize = InitialOnlyOffset;
}
