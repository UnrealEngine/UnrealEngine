// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	UE_LOGF(LogMassIrisReplication, Log
		, "[ProfileBuilder] BuildFromComposition: %d fragment types in archetype", FragmentTypes.Num());

	if (FragmentTypes.IsEmpty())
	{
		UE_LOGF(LogMassIrisReplication, Warning, "[ProfileBuilder] No fragment types found in composition.");
		return nullptr;
	}

	TArray<FMassNetFragmentFieldDesc> ReplicatedFragments;
	ReplicatedFragments.Reserve(FragmentTypes.Num());

	// One snapshot for the whole build, so every fragment is classified against the same rule set.
	// Evaluated against the RAW composition, not the post-exclusion replicated set: that set is this
	// resolution's output, so feeding it back in would be circular.
	TArray<FName> ArmedMarkers;
	const FMassNetResolvedExclusions Resolved = Exclusions.ResolveForFragmentSet(FragmentTypes, &ArmedMarkers);

	for (const UScriptStruct* FragmentType : FragmentTypes)
	{
		// ExportTypes yields live types only. Skipped rather than assumed, since ScanFragment takes a
		// reference. Contributes nothing either way, as no payload means no profile entry.
		if (FragmentType == nullptr)
		{
			continue;
		}

		// Whole-fragment exclusion (server-only): an excluded fragment never enters the profile, so
		// it is absent from FragmentTypePaths and the client never receives it. Logged distinctly
		// from the zero-payload path below so the two reasons are not conflated.
		if (Resolved.IsFragmentExcluded(FragmentType))
		{
			UE_LOGF(LogMassIrisReplication, Log
				, "[ProfileBuilder]   Fragment '%ls': excluded by config (whole-fragment exclusion)"
				, *FragmentType->GetName());
			continue;
		}

		FMassNetFragmentFieldDesc Desc = ScanFragment(*FragmentType, Resolved);
		if (Desc.HasPayload())
		{
			LogReplicatedFragmentSummary(TEXT("ProfileBuilder"), FragmentType, Desc);
			ReplicatedFragments.Add(MoveTemp(Desc));
		}
		else
		{
			// Surface zero-payload fragments at Log level. Either the USTRUCT declares no UPROPERTYs, or
			// the scan dropped every one it had (per-property exclusion, or non-POD / FName / editor-only
			// / CPF_RepSkip). Includes MassIrisReplication plumbing fragments (FMassNetReplicationFragment,
			// FMassNetSchemaFragment) and any author USTRUCT that the author may have meant to add
			// UPROPERTYs to. Tags live in FMassTagBitSet and never reach this loop, so this branch is not
			// noise from a tag-heavy archetype.
			UE_LOGF(LogMassIrisReplication, Log
				, "[ProfileBuilder]   Fragment '%ls': no scannable UPROPERTY fields left for the wire"
				, *FragmentType->GetName());
		}
	}

	if (ReplicatedFragments.IsEmpty())
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ProfileBuilder] No fragments with replicated properties found. Profile is empty.");
		return nullptr;
	}

	TSharedPtr<FMassNetReplicationProfile> Profile = MakeShared<FMassNetReplicationProfile>();
	Profile->Fragments = MoveTemp(ReplicatedFragments);

	// Markers that armed here but carry no payload never reach the wire, so the receiver cannot see them.
	// Shipping them is what lets it arm the same rules instead of hashing a different SchemaId.
	if (!ArmedMarkers.IsEmpty())
	{
		TSet<FName> WirePaths;
		WirePaths.Reserve(Profile->Fragments.Num());
		TStringBuilder<256> PathBuilder;
		for (const FMassNetFragmentFieldDesc& Desc : Profile->Fragments)
		{
			PathBuilder.Reset();
			Desc.FragmentType->GetPathName(nullptr, PathBuilder);
			WirePaths.Add(FName(PathBuilder.ToView()));
		}
		for (const FName Marker : ArmedMarkers)
		{
			if (!WirePaths.Contains(Marker))
			{
				Profile->ExtraScopePaths.Add(Marker);
			}
		}
	}

	Profile->SchemaId = ComputeSchemaId(Profile->Fragments);

	// Belt and braces on ComputeSchemaId's empty-set contract. Unreachable today, since the empty check
	// above already returned, and a descriptor can no longer carry a null type.
	if (Profile->SchemaId == InvalidMassNetSchemaId)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ProfileBuilder] No SchemaId could be computed for this composition (%d fragments); "
				 "refusing to build a profile."
			, Profile->Fragments.Num());
		return nullptr;
	}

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
		UE_LOGF(LogMassIrisReplication, Error
			, "[ProfileBuilder] Profile SchemaId=0x%08X has %u bytes of ReplicateOnce (initial-only) fields, "
				 "exceeding the wire cap of %u. Profile rejected - reduce the ReplicateOnceProperties set for this "
				 "archetype. No entity of this archetype will replicate."
			, Profile->SchemaId, Profile->InitialOnlySize, UE::MassNetWireLimits::MaxInitialBlobBytes);
		return nullptr;
	}

	UE_LOGF(LogMassIrisReplication, Log
		, "[ProfileBuilder] Built profile: SchemaId=0x%08X, %d fragments, SlotSize=%u bytes, TotalReplicatedSize=%u bytes"
		, Profile->SchemaId, Profile->Fragments.Num(), Profile->SlotSize, Profile->TotalReplicatedSize);

	return Profile;
}

namespace UE::Mass::Net::Private
{
	/** True when Property is a hard object reference, or a struct made only of them. OutFields is partial on false
	 *  and must be discarded. */
	static bool CollectObjectRefFields(const FProperty& Property, const uint32 ContainerOffset, const FString& ParentPath
		, TArray<FMassNetObjectRefField>& OutFields)
	{
		// The client validates a reference against PropertyClass only, so a class reference with a typed MetaClass
		// cannot be checked there.
		const FClassProperty* ClassProperty = CastField<const FClassProperty>(&Property);
		if (ClassProperty != nullptr && ClassProperty->MetaClass != UObject::StaticClass())
		{
			return false;
		}

		const FString MemberPath = ParentPath.IsEmpty() ? Property.GetName() : ParentPath + TEXT(".") + Property.GetName();

		for (int32 ArrayIndex = 0; ArrayIndex < Property.ArrayDim; ++ArrayIndex)
		{
			const int32 ElementByteOffset = Property.GetOffset_ForInternal() + ArrayIndex * Property.GetElementSize();
			const uint32 ElementOffset = ContainerOffset + static_cast<uint32>(ElementByteOffset);
			const FString ElementPath = Property.ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *MemberPath, ArrayIndex) : MemberPath;

			if (const FObjectProperty* ObjectProperty = CastField<const FObjectProperty>(&Property))
			{
				FMassNetObjectRefField& Field = OutFields.AddDefaulted_GetRef();
				Field.Property = ObjectProperty;
				Field.OffsetInFragment = ElementOffset;
				Field.MemberPath = ElementPath;
				continue;
			}

			const FStructProperty* StructProperty = CastField<const FStructProperty>(&Property);
			if (StructProperty == nullptr || StructProperty->Struct == nullptr)
			{
				return false;
			}

			bool bHasReference = false;
			for (TFieldIterator<FProperty> It(StructProperty->Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				if (It->HasAllPropertyFlags(CPF_RepSkip) || It->IsEditorOnlyProperty())
				{
					continue;
				}
				if (!CollectObjectRefFields(**It, ElementOffset, ElementPath, OutFields))
				{
					return false;
				}
				bHasReference = true;
			}

			if (!bHasReference)
			{
				return false;
			}
		}

		return true;
	}

	/** True when Property is, or transitively contains, an object or interface pointer of any kind. */
	static bool ContainsObjectPointer(const FProperty& Property)
	{
		if (Property.IsA<FObjectPropertyBase>() || Property.IsA<FInterfaceProperty>())
		{
			return true;
		}

		const FStructProperty* StructProperty = CastField<const FStructProperty>(&Property);
		if (StructProperty == nullptr || StructProperty->Struct == nullptr)
		{
			return false;
		}

		for (TFieldIterator<FProperty> It(StructProperty->Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (ContainsObjectPointer(**It))
			{
				return true;
			}
		}
		return false;
	}

	/** The first class reference with a MetaClass narrower than UObject in Property or its nested structs, skipping
	 *  the members CollectObjectRefFields skips. */
	static const FClassProperty* FindTypedClassReference(const FProperty& Property)
	{
		const FClassProperty* ClassProperty = CastField<const FClassProperty>(&Property);
		if (ClassProperty != nullptr && ClassProperty->MetaClass != UObject::StaticClass())
		{
			return ClassProperty;
		}

		const FStructProperty* StructProperty = CastField<const FStructProperty>(&Property);
		if (StructProperty == nullptr || StructProperty->Struct == nullptr)
		{
			return nullptr;
		}

		for (TFieldIterator<FProperty> It(StructProperty->Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (It->HasAllPropertyFlags(CPF_RepSkip) || It->IsEditorOnlyProperty())
			{
				continue;
			}
			if (const FClassProperty* NestedClassProperty = FindTypedClassReference(**It))
			{
				return NestedClassProperty;
			}
		}
		return nullptr;
	}
}

FMassNetFragmentFieldDesc FMassNetProfileBuilder::ScanFragment(const UScriptStruct& FragmentType
	, const FMassNetResolvedExclusions& Exclusions
	, EMassNetScanLogging Logging)
{
	const bool bLog = (Logging == EMassNetScanLogging::Enabled);

	FMassNetFragmentFieldDesc Desc(FragmentType);

	// Custom-serializer path: a fragment that opts into IMassNetFragmentSerializer bypasses
	// the per-property POD scan entirely. The opaque slot's size, layout, and version are
	// declared by the serializer; the profile records only its presence.
	if (const IMassNetFragmentSerializer* CustomSerializer =
		FMassNetFragmentSerializerRegistry::Get().Find(&FragmentType))
	{
		Desc.Serializer = CustomSerializer;
		Desc.TotalFieldSize = CustomSerializer->GetSlotSize();
		UE_CLOGF(bLog, LogMassIrisReplication, Log
			, "[ProfileBuilder]     Fragment '%ls' uses custom serializer (slot=%u bytes, version=%ls)."
			, *FragmentType.GetName(), Desc.TotalFieldSize, *CustomSerializer->GetVersionTag().ToString());

		// Per-property rules do not apply to a custom-serialized fragment - its slot is opaque, so
		// individual fields can be neither dropped nor marked ReplicateOnce. Warn (and ignore) if the
		// config names such a property, so the author learns the entry is inert rather than silently
		// mis-believing the field is excluded / shipped-once.
		if (Exclusions.ExcludedPropsByFragment.Contains(FragmentType.GetFName())
			|| Exclusions.ReplicateOnceByFragment.Contains(FragmentType.GetFName()))
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Warning
				, "[ProfileBuilder]     Fragment '%ls' has a custom serializer; per-property exclusion / "
					 "ReplicateOnce entries for it are ignored (the serialized slot is opaque). Use whole-fragment "
					 "exclusion if you want to drop it entirely."
				, *FragmentType.GetName());
		}
		return Desc;
	}

	uint32 FieldSizeAccum = 0;

	for (TFieldIterator<FProperty> It(&FragmentType, EFieldIteratorFlags::IncludeSuper); It; ++It)
	{
		const FProperty* Property = *It;

		if (Property->HasAllPropertyFlags(CPF_RepSkip))
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Verbose
				, "[ProfileBuilder]     Property '%ls::%ls' has CPF_RepSkip - excluded"
				, *FragmentType.GetName(), *Property->GetName());
			continue;
		}

		// Editor-only properties exist in editor/PIE builds but are stripped from cooked builds.
		// Including them would make a PIE server and a cooked client scan different field sets and
		// compute different SchemaIds, hard-rejecting each other. Skip them so the schema is identical
		// across build configurations.
		if (Property->IsEditorOnlyProperty())
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Verbose
				, "[ProfileBuilder]     Property '%ls::%ls' is editor-only - excluded"
				, *FragmentType.GetName(), *Property->GetName());
			continue;
		}

		// Per-property NotReplicated (INI or registry): additive to CPF_RepSkip, reaches engine fragments
		// the licensee cannot annotate. Load-bearing on the client, so both ends must classify alike, and
		// nothing here makes them: an INI entry relies on both installs carrying the same config, a registry
		// entry on both ends registering the same set before their first snapshot build, and a marker-scoped
		// one additionally on the marker meeting its constraint. Divergence in any of them surfaces as the
		// client-side SchemaId reject rather than a silent mis-apply. See
		// FMassNetReplicationExclusionRegistry for the registration contract.
		if (Exclusions.IsPropertyExcluded(&FragmentType, Property))
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Verbose
				, "[ProfileBuilder]     Property '%ls::%ls' excluded (config)"
				, *FragmentType.GetName(), *Property->GetName());

			// Exclusion is tested first, so naming the same field ReplicateOnce has no effect. Reported here
			// because this is the only point where the fragment and property are unambiguous: a scan of the
			// rule sets sees candidate name keys, not types.
			UE_CLOGF(bLog && Exclusions.IsPropertyReplicateOnce(&FragmentType, Property), LogMassIrisReplication
				, Warning
				, "[ProfileBuilder]     Property '%ls::%ls' is both excluded and ReplicateOnce; exclusion wins, "
					 "so the ReplicateOnce designation is ignored."
				, *FragmentType.GetName(), *Property->GetName());
			continue;
		}

		// Object references replicate through the proxy's reference array. Checked before the POD test, which a raw
		// UObject* also passes.
		{
			const uint32 FragmentRootOffset = 0;
			TArray<FMassNetObjectRefField> RefFields;
			if (UE::Mass::Net::Private::CollectObjectRefFields(*Property, FragmentRootOffset, FString(), RefFields))
			{
				UE_CLOGF(bLog && Exclusions.IsPropertyReplicateOnce(&FragmentType, Property), LogMassIrisReplication, Warning
					, "[ProfileBuilder]     Property '%ls::%ls' is an object reference; ReplicateOnce is ignored and it "
						 "replicates whenever it changes."
					, *FragmentType.GetName(), *Property->GetName());
				for (const FMassNetObjectRefField& Field : RefFields)
				{
					UE_CLOGF(bLog, LogMassIrisReplication, Verbose
						, "[ProfileBuilder]     Property '%ls::%ls' - INCLUDED (object reference)"
						, *FragmentType.GetName(), *Field.MemberPath);
				}
				Desc.ObjectRefFields.Append(MoveTemp(RefFields));
				continue;
			}
		}

		// Typed class references stop at CollectObjectRefFields, and moving them into another struct does not help.
		if (const FClassProperty* ClassProperty = UE::Mass::Net::Private::FindTypedClassReference(*Property))
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Warning
				, "[ProfileBuilder]     Property '%ls::%ls' holds a class reference to %ls, which clients cannot validate - "
					"excluded from replication. Mark it UPROPERTY(NotReplicated)."
				, *FragmentType.GetName(), *Property->GetName(), *GetNameSafe(ClassProperty->MetaClass));
			continue;
		}

		// Class, weak or soft pointers, and structs mixing object pointers with other members, can pass the POD test, and
		// copying them would ship server pointers to the client.
		if (UE::Mass::Net::Private::ContainsObjectPointer(*Property))
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Warning
				, "[ProfileBuilder]     Property '%ls::%ls' holds object pointers that only replicate as hard references "
					"(type: %ls) - excluded from replication. Use hard references in a struct of their own, or mark it "
					"UPROPERTY(NotReplicated)."
				, *FragmentType.GetName(), *Property->GetName(), *Property->GetCPPType());
			continue;
		}

		// Only include properties safe for raw FMemory::Memcpy into flat staging buffers.
		// CPF_IsPlainOldData is set via TIsPODType<T>::Value (see Class.h TCppStructOps) -
		// covers FVector, FTransform, FQuat, FName, all numeric/enum types.
		// Excludes TArray, FString, TMap which have internal heap pointers
		// that corrupt when binary-copied between staging buffers.
		if (!Property->HasAllPropertyFlags(CPF_IsPlainOldData))
		{
			UE_CLOGF(bLog, LogMassIrisReplication, Warning
				, "[ProfileBuilder]     Property '%ls::%ls' is NOT plain-old-data (type: %ls) - excluded from replication. "
					"Mark UPROPERTY(NotReplicated) to suppress this warning."
				, *FragmentType.GetName(), *Property->GetName(), *Property->GetCPPType());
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
			UE_CLOGF(bLog, LogMassIrisReplication, Warning
				, "[ProfileBuilder]     Property '%ls::%ls' is an FName - excluded from replication. "
					"FName is a per-process name-table index that resolves to garbage after a raw copy; "
					"provide a custom IMassNetFragmentSerializer to replicate a name."
				, *FragmentType.GetName(), *Property->GetName());
			continue;
		}

		// ReplicateOnce (INI or registry): partitions a POD field into the initial-only set - shipped once in
		// the creation header at spawn, never in the per-frame state slot. Initial-only bytes go to
		// InitialOnlyFieldSize, never FieldSizeAccum / TotalFieldSize, so the per-frame absent-fragment
		// buffer advance in sync/apply stays correct.
		if (Exclusions.IsPropertyReplicateOnce(&FragmentType, Property))
		{
			Desc.InitialOnlyProperties.Add(Property);
			Desc.InitialOnlyFieldSize += static_cast<uint32>(Property->GetSize());
			UE_CLOGF(bLog, LogMassIrisReplication, Verbose
				, "[ProfileBuilder]     Property '%ls::%ls' size=%d - INITIAL-ONLY (ReplicateOnce, creation header)"
				, *FragmentType.GetName(), *Property->GetName(), Property->GetSize());
		}
		else
		{
			Desc.Properties.Add(Property);
			FieldSizeAccum += static_cast<uint32>(Property->GetSize());
			UE_CLOGF(bLog, LogMassIrisReplication, Verbose
				, "[ProfileBuilder]     Property '%ls::%ls' size=%d - INCLUDED (POD)"
				, *FragmentType.GetName(), *Property->GetName(), Property->GetSize());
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
	// order.
	static bool FragmentDescLexicalLess(const FMassNetFragmentFieldDesc& A, const FMassNetFragmentFieldDesc& B)
	{
		const FName NameA = A.FragmentType->GetFName();
		const FName NameB = B.FragmentType->GetFName();
		if (NameA != NameB)
		{
			return NameA.LexicalLess(NameB);
		}
		const FString PathA = A.FragmentType->GetPathName();
		const FString PathB = B.FragmentType->GetPathName();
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

			// Wire-format break if this value changes; bump MassNetProtocolVersion with it.
			static constexpr uint32 ObjectRefPartitionTag = 0x2U;
			for (const FMassNetObjectRefField& Field : Desc.ObjectRefFields)
			{
				const FString CppType = static_cast<const FProperty*>(Field.Property)->GetCPPType();
				Hash = FCrc::StrCrc32(*Field.MemberPath, Hash);
				Hash = FCrc::StrCrc32(*CppType, Hash);
				Hash = HashCombineFast(Hash, GetTypeHash(Ordinal));
				Hash = HashCombineFast(Hash, GetTypeHash(ObjectRefPartitionTag));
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
	if (Desc.Serializer)
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[%ls]   Fragment '%ls': custom serializer, slot=%u bytes, version=%ls"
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

	FString ObjectRefList;
	for (int32 Idx = 0; Idx < Desc.ObjectRefFields.Num(); ++Idx)
	{
		if (Idx > 0 || !PropertyList.IsEmpty() || !InitialOnlyList.IsEmpty())
		{
			ObjectRefList += TEXT(", ");
		}
		const FMassNetObjectRefField& Field = Desc.ObjectRefFields[Idx];
		ObjectRefList += FString::Printf(TEXT("%s (%s) [ref]"), *Field.MemberPath, *static_cast<const FProperty*>(Field.Property)->GetCPPType());
	}

	UE_LOGF(LogMassIrisReplication, Log
		, "[%ls]   Fragment '%ls': %d UPROPERTY%s on the wire = { %ls%ls%ls }, total %u bytes (+%u initial-only, %d object refs). "
			 "Mark fields UPROPERTY(NotReplicated) to exclude (UE struct-replication convention)."
		, Label
		, *FragmentType->GetName()
		, Desc.Properties.Num()
		, Desc.Properties.Num() == 1 ? "" : "s"
		, *PropertyList
		, *InitialOnlyList
		, *ObjectRefList
		, Desc.TotalFieldSize
		, Desc.InitialOnlyFieldSize
		, Desc.ObjectRefFields.Num());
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

	// Second pass: sum the initial-only (ReplicateOnce, config-classified) fields across all fragments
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
	int32 NumObjectRefs = 0;
	for (const FMassNetFragmentFieldDesc& Desc : Profile.Fragments)
	{
		for (const FProperty* Property : Desc.InitialOnlyProperties)
		{
			InitialOnlyOffset += static_cast<uint32>(Property->GetSize());
		}
		NumObjectRefs += Desc.ObjectRefFields.Num();
	}
	Profile.InitialOnlySize = InitialOnlyOffset;
	Profile.NumObjectRefs = NumObjectRefs;
}
