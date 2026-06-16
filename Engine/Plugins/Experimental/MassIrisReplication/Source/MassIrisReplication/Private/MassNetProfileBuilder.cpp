// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetProfileBuilder.h"
#include "MassNetTypes.h"
#include "MassNetFragmentSerializer.h"
#include "MassEntityTypes.h"
#include "UObject/UnrealType.h"

TSharedPtr<FMassNetReplicationProfile> FMassNetProfileBuilder::BuildFromComposition(
	const FMassArchetypeCompositionDescriptor& Composition)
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

	for (const UScriptStruct* FragmentType : FragmentTypes)
	{
		FMassNetFragmentFieldDesc Desc = ScanFragment(FragmentType);
		const bool bHasPayload = Desc.Properties.Num() > 0 || Desc.Serializer != nullptr;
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

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[ProfileBuilder] Built profile: SchemaId=0x%08X, %d fragments, SlotSize=%u bytes, TotalReplicatedSize=%u bytes")
		, Profile->SchemaId, Profile->Fragments.Num(), Profile->SlotSize, Profile->TotalReplicatedSize);

	return Profile;
}

FMassNetFragmentFieldDesc FMassNetProfileBuilder::ScanFragment(const UScriptStruct* FragmentType)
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

		UE_LOG(LogMassIrisReplication, Verbose
			, TEXT("[ProfileBuilder]     Property '%s::%s' size=%d - INCLUDED (POD)")
			, *FragmentType->GetName(), *Property->GetName(), Property->GetSize());

		Desc.Properties.Add(Property);
		FieldSizeAccum += static_cast<uint32>(Property->GetSize());
	}

	Desc.TotalFieldSize = FieldSizeAccum;
	return Desc;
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

	SortedIndices.Sort([&Fragments](const int32 IdxA, const int32 IdxB)
	{
		return Fragments[IdxA].FragmentType->GetFName().LexicalLess(Fragments[IdxB].FragmentType->GetFName());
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

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[%s]   Fragment '%s': %d UPROPERTY%s on the wire = { %s }, total %u bytes. "
			 "Mark fields UPROPERTY(NotReplicated) to exclude (UE struct-replication convention).")
		, Label
		, *FragmentType->GetName()
		, Desc.Properties.Num()
		, Desc.Properties.Num() == 1 ? TEXT("") : TEXT("s")
		, *PropertyList
		, Desc.TotalFieldSize);
}

void FMassNetProfileBuilder::BuildSlotLayout(FMassNetReplicationProfile& Profile)
{
	// Sort fragments by FName before computing slot offsets. ComputeSchemaId already
	// hashes a sorted snapshot, but `Profile.Fragments` itself is otherwise left in the
	// caller's insertion order - so the packed-buffer traversal in the sync/apply
	// processors would depend on an implicit contract "server and client both happen to
	// produce Fragments in the same order". Sorting here makes layout deterministic by
	// construction regardless of either side mutating Fragments post-construction.
	Profile.Fragments.Sort([](const FMassNetFragmentFieldDesc& FragA, const FMassNetFragmentFieldDesc& FragB)
	{
		const FName NameA = FragA.FragmentType ? FragA.FragmentType->GetFName() : NAME_None;
		const FName NameB = FragB.FragmentType ? FragB.FragmentType->GetFName() : NAME_None;
		return NameA.LexicalLess(NameB);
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
}
