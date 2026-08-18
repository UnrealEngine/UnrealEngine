// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetObjectFactory.h"
#include "MassNetProxy.h"
#include "MassNetServerSubsystem.h"
#include "MassNetClientSubsystem.h"
#include "MassEntityTemplate.h"
#include "MassSpawnerSubsystem.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/Element.h"
#include "MassLODFragments.h"
#include "MassNetSimulationTagRegistry.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectGridFilter.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetObjectFactory)

namespace UE::MassNetSimTagCache
{
	// The simulation-tag set stripped from every client entity is process-wide
	// (FMassNetSimulationTagRegistry::Get()) and identical across every factory instance and
	// connection. Rebuilding the FMassArchetypeCompositionDescriptor inside PostInstantiation -
	// which Iris invokes per-object with no batching - is O(connections*entities) on a join storm.
	// Cache the descriptor at file scope and rebuild only when the registry's tag set changes.
	//
	// We gate the rebuild on the registry's change-generation counter, NOT on the tag COUNT: an
	// Unregister(A)+Register(B) pair leaves Num() unchanged but changes the SET, so a count-based
	// gate would hand back a stale descriptor that strips the wrong tags. The generation counter
	// bumps on every successful mutation, catching equal-cardinality set swaps. Build order is
	// irrelevant - RemoveCompositionFromEntity is set-based, not order-sensitive.
	static FMassArchetypeCompositionDescriptor GCachedSimTags;
	static uint32 GCachedTagGeneration = MAX_uint32;

	// Returns the descriptor of simulation tags to strip, rebuilding it only when the registry's
	// generation has changed since the last call. Single-threaded use: PostInstantiation runs on
	// the game thread alongside registry mutations.
	static const FMassArchetypeCompositionDescriptor& GetSimTagsToStrip(
		const TConstArrayView<const UScriptStruct*>& RegisteredTags, const uint32 RegistryGeneration)
	{
		if (RegistryGeneration != GCachedTagGeneration)
		{
			GCachedSimTags = FMassArchetypeCompositionDescriptor();
			for (const UScriptStruct* TagType : RegisteredTags)
			{
				GCachedSimTags.GetElementsBitSet().Add(TagType);
			}
			GCachedTagGeneration = RegistryGeneration;
		}
		return GCachedSimTags;
	}
}

namespace UE::Net
{

FString FMassNetCreationHeader::ToString() const
{
	return FString::Printf(
		TEXT("\n\tFMassNetCreationHeader (ProtocolId:0x%x):\n\t"
			 "ProtocolVersion=%u TemplateId=%u SchemaId=%u FragmentTypes=%d TemplateGuid=%s FlavorHash=%u")
		, GetProtocolId(), ProtocolVersion, TemplateId, SchemaId, FragmentTypePaths.Num()
		, *TemplateConfigGuid.ToString(), TemplateFlavorHash);
}

} // namespace UE::Net

//----------------------------------------------------------------------//

static const FName MassNetFactoryName(TEXT("MassNetObjectFactory"));

FName UMassNetObjectFactory::GetFactoryName()
{
	return MassNetFactoryName;
}

void UMassNetObjectFactory::OnInit()
{
	Super::OnInit();

	UWorld* World = GetWorld();
	if (World)
	{
		// Either or both may resolve depending on world net mode. ListenServer worlds get both.
		ServerSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(World);
		ClientSubsystem = UWorld::GetSubsystem<UMassNetClientSubsystem>(World);
	}
}

//----------------------------------------------------------------------//
//  Header creation / serialization (SERVER)
//----------------------------------------------------------------------//

TUniquePtr<UE::Net::FNetObjectCreationHeader> UMassNetObjectFactory::CreateAndFillHeader(
	UE::Net::FNetRefHandle Handle)
{
	using namespace UE::Net;

	// Bridge is the base-class member set by Iris. Null-check it before dereferencing, matching
	// the defensive pattern the other factory methods use (InstantiateReplicatedObjectFromHeader,
	// PostInstantiation) - a null Bridge here would otherwise crash on GetReplicatedObject.
	if (!Bridge)
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "UMassNetObjectFactory::CreateAndFillHeader: null Bridge for handle %ls"
			, *Handle.ToString());
		return nullptr;
	}

	UObject* Instance = Bridge->GetReplicatedObject(Handle);
	UMassNetGenericProxy* Proxy = Cast<UMassNetGenericProxy>(Instance);

	if (!Proxy)
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "UMassNetObjectFactory::CreateAndFillHeader: No proxy for handle %ls"
			, *Handle.ToString());
		return nullptr;
	}

	TUniquePtr<FMassNetCreationHeader> Header = MakeUnique<FMassNetCreationHeader>();
	Header->TemplateId = Proxy->TemplateId;
	Header->SchemaId = Proxy->Profile.IsValid() ? Proxy->Profile->SchemaId : InvalidMassNetSchemaId;
	Header->TemplateConfigGuid = Proxy->TemplateConfigGuid;
	Header->TemplateFlavorHash = Proxy->TemplateFlavorHash;
	Header->EntityNetID = Proxy->EntityNetID;

	// Pack fragment type paths so the client can reconstruct the profile.
	if (Proxy->Profile.IsValid())
	{
		for (const FMassNetFragmentFieldDesc& FragDesc : Proxy->Profile->Fragments)
		{
			Header->FragmentTypePaths.Add(FragDesc.FragmentType->GetPathName());
		}
		// Payload-less scope markers, which the receiver cannot derive from the fragment list.
		for (const FName Marker : Proxy->Profile->ExtraScopePaths)
		{
			Header->ExtraScopePaths.Add(Marker.ToString());
		}
	}

	// Pack the initial-only (ReplicateOnce) fields once into the creation header.
	//
	// Reads live entity fragment data on the game thread. CreateAndFillHeader is invoked from the
	// Iris creation path, which runs on the GT, and Mass entity destruction also resolves on the GT
	// - so the IsEntityValid check below stays valid through the subsequent fragment reads. If
	// either path ever moves off the GT this read would need its own synchronization.
	if (Proxy->Profile.IsValid() && Proxy->Profile->InitialOnlySize > 0)
	{
		Header->InitialFieldBlob.SetNumZeroed(static_cast<int32>(Proxy->Profile->InitialOnlySize));

		// Resolve the world to read live entity fragment data. The factory's cached ServerSubsystem
		// can be null here: the factory instance Iris uses to pack headers is not guaranteed to be the
		// one whose OnInit resolved the subsystem. Fall back to the bridge's net-driver world - the
		// same resolution InstantiateReplicatedObjectFromHeader uses on the client side - and lazily
		// cache ServerSubsystem off it for later calls. Without this, every header packs a zeroed blob
		// and ReplicateOnce fields arrive at their zero-initialized value instead of the spawn value.
		UWorld* World = ServerSubsystem ? ServerSubsystem->GetWorld() : nullptr;
		if (!World)
		{
			if (UEngineReplicationBridge* EngineBridge = Cast<UEngineReplicationBridge>(Bridge))
			{
				if (UNetDriver* NetDriver = EngineBridge->GetNetDriver())
				{
					World = NetDriver->GetWorld();
				}
			}
			if (!World)
			{
				World = GetWorld();
			}
			if (World && !ServerSubsystem)
			{
				ServerSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(World);
			}
		}
		UMassEntitySubsystem* MassSub = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
		if (MassSub && MassSub->GetEntityManager().IsEntityValid(Proxy->EntityHandle))
		{
			const FMassEntityManager& EM = MassSub->GetEntityManager();
			const FMassEntityView EntityView(EM, Proxy->EntityHandle);
			uint8* BlobData = Header->InitialFieldBlob.GetData();
			uint32 BlobOffset = 0;
			bool bAbortPack = false;
			for (const FMassNetFragmentFieldDesc& FragDesc : Proxy->Profile->Fragments)
			{
				if (bAbortPack)
				{
					break;   // outer-loop abort: matches the sync processor's bAbortPack pattern
				}
				const uint8* FragmentData = EntityView.GetFragmentDataStruct(FragDesc.FragmentType).GetMemory();
				for (const FProperty* Prop : FragDesc.InitialOnlyProperties)
				{
					const uint32 Size = static_cast<uint32>(Prop->GetSize());
					if (BlobOffset + Size > Proxy->Profile->InitialOnlySize)
					{
						UE_LOGF(LogMassIrisReplication, Warning
							, "[Factory] CreateAndFillHeader: initial-blob overrun at %u (size %u, blob %u). Aborting pack."
							, BlobOffset, Size, Proxy->Profile->InitialOnlySize);
						bAbortPack = true;
						break;
					}
					if (FragmentData)
					{
						const void* Src = Prop->ContainerPtrToValuePtr<void>(FragmentData);
						FMemory::Memcpy(BlobData + BlobOffset, Src, Size);
					}
					// else: absent fragment -> leave the zeroed bytes (SetNumZeroed above).
					BlobOffset += Size;
				}
			}

			if (bAbortPack)
			{
				// The blob was pre-sized to the full InitialOnlySize; an aborted pack has only
				// partial data and the rest is zero-padding. Empty it so the client's exact-size
				// guard in PostInstantiation rejects the whole apply rather than writing a
				// half-packed (and zero-tailed) blob over the entity's initial-only fields.
				Header->InitialFieldBlob.Reset();
			}
		}
		else
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[Factory] CreateAndFillHeader: entity %ls invalid; shipping zeroed initial blob."
				, *Proxy->EntityHandle.DebugGetDescription());
		}
	}

	return Header;
}

bool UMassNetObjectFactory::SerializeHeader(
	const UE::Net::FCreationHeaderContext& Context
	, const UE::Net::FNetObjectCreationHeader* Header)
{
	using namespace UE::Net;

	const FMassNetCreationHeader* MassHeader =
		static_cast<const FMassNetCreationHeader*>(Header);

	FNetBitStreamWriter* Writer = Context.Serialization.GetBitStreamWriter();

	// ProtocolVersion is the first field on the wire so a mismatched receiver rejects the
	// header before reading anything else (and certainly before any allocation in
	// DeserializeHeader).
	Writer->WriteBits(MassHeader->ProtocolVersion, 32);
	Writer->WriteBits(MassHeader->TemplateId, 32);
	Writer->WriteBits(MassHeader->SchemaId, 32);

	// Write template GUID (4 x 32-bit) + FlavorHash (32-bit) for client-side template-based spawning.
	Writer->WriteBits(MassHeader->TemplateConfigGuid.A, 32);
	Writer->WriteBits(MassHeader->TemplateConfigGuid.B, 32);
	Writer->WriteBits(MassHeader->TemplateConfigGuid.C, 32);
	Writer->WriteBits(MassHeader->TemplateConfigGuid.D, 32);
	Writer->WriteBits(MassHeader->TemplateFlavorHash, 32);

	// Write EntityNetID for client-side actor-entity binding.
	Writer->WriteBits(MassHeader->EntityNetID.IsValid() ? MassHeader->EntityNetID.GetValue() : 0u, 32);

	// Write fragment type paths so the client can reconstruct the profile.
	// Fail loud if a profile ever exceeds the wire-format limits (16-bit count, 16-bit
	// per-path length). Real profiles are tiny - this guards against silent truncation if
	// engine evolution ever changes the situation.
	const int32 NumFragmentTypesSigned = MassHeader->FragmentTypePaths.Num();
	checkf(NumFragmentTypesSigned >= 0
		&& NumFragmentTypesSigned <= int32(UE::MassNetWireLimits::MaxFragmentTypesPerHeader)
		, TEXT("Profile has %d fragment types; wire-format cap is %u.")
		, NumFragmentTypesSigned, UE::MassNetWireLimits::MaxFragmentTypesPerHeader);
	const uint32 NumFragmentTypes = static_cast<uint32>(NumFragmentTypesSigned);
	Writer->WriteBits(NumFragmentTypes, 16);
	for (const FString& Path : MassHeader->FragmentTypePaths)
	{
		// Write path as length-prefixed UTF-8 string.
		FTCHARToUTF8 Utf8(*Path);
		const int32 LenSigned = Utf8.Length();
		checkf(LenSigned >= 0
			&& LenSigned <= int32(UE::MassNetWireLimits::MaxFragmentTypePathBytes)
			, TEXT("Fragment-type path '%s' is %d bytes; wire-format cap is %u.")
			, *Path, LenSigned, UE::MassNetWireLimits::MaxFragmentTypePathBytes);
		const uint32 Len = static_cast<uint32>(LenSigned);
		Writer->WriteBits(Len, 16);
		for (uint32 ByteIdx = 0; ByteIdx < Len; ++ByteIdx)
		{
			Writer->WriteBits(static_cast<uint8>(Utf8.Get()[ByteIdx]), 8);
		}
	}

	// Write the armed payload-less scope markers. Same caps and encoding as the fragment paths above; a
	// compliant sender writes a 16-bit zero here in the common case.
	const int32 NumExtraScopesSigned = MassHeader->ExtraScopePaths.Num();
	checkf(NumExtraScopesSigned >= 0
		&& NumExtraScopesSigned <= int32(UE::MassNetWireLimits::MaxFragmentTypesPerHeader)
		, TEXT("Profile has %d extra scope paths; wire-format cap is %u.")
		, NumExtraScopesSigned, UE::MassNetWireLimits::MaxFragmentTypesPerHeader);
	Writer->WriteBits(static_cast<uint32>(NumExtraScopesSigned), 16);
	for (const FString& Path : MassHeader->ExtraScopePaths)
	{
		FTCHARToUTF8 Utf8(*Path);
		const int32 LenSigned = Utf8.Length();
		checkf(LenSigned >= 0
			&& LenSigned <= int32(UE::MassNetWireLimits::MaxFragmentTypePathBytes)
			, TEXT("Scope-marker path '%s' is %d bytes; wire-format cap is %u.")
			, *Path, LenSigned, UE::MassNetWireLimits::MaxFragmentTypePathBytes);
		const uint32 Len = static_cast<uint32>(LenSigned);
		Writer->WriteBits(Len, 16);
		for (uint32 ByteIdx = 0; ByteIdx < Len; ++ByteIdx)
		{
			Writer->WriteBits(static_cast<uint8>(Utf8.Get()[ByteIdx]), 8);
		}
	}

	// Write the initial-only field blob (ReplicateOnce bytes shipped once at spawn) at the END.
	const int32 BlobLenSigned = MassHeader->InitialFieldBlob.Num();
	checkf(BlobLenSigned >= 0 && BlobLenSigned <= int32(UE::MassNetWireLimits::MaxInitialBlobBytes)
		, TEXT("Initial-field blob is %d bytes; wire-format cap is %u.")
		, BlobLenSigned, UE::MassNetWireLimits::MaxInitialBlobBytes);
	const uint32 BlobLen = static_cast<uint32>(BlobLenSigned);
	Writer->WriteBits(BlobLen, 32);   // 32-bit: blobs can exceed 16-bit
	for (uint32 ByteIdx = 0; ByteIdx < BlobLen; ++ByteIdx)
	{
		Writer->WriteBits(MassHeader->InitialFieldBlob[ByteIdx], 8);
	}

	return !Writer->IsOverflown();
}

TUniquePtr<UE::Net::FNetObjectCreationHeader> UMassNetObjectFactory::CreateAndDeserializeHeader(
	const UE::Net::FCreationHeaderContext& Context)
{
	using namespace UE::Net;

	FNetBitStreamReader* Reader = Context.Serialization.GetBitStreamReader();

	TUniquePtr<FMassNetCreationHeader> Header = MakeUnique<FMassNetCreationHeader>();

	// Protocol-version check runs first. A mismatch means the wire format itself differs
	// between server and client builds; reject before allocating anything else (in
	// particular, before Reserve on FragmentTypePaths below).
	const uint32 ReceivedProtocolVersion = Reader->ReadBits(32);
	if (ReceivedProtocolVersion != MassNetProtocolVersion)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Factory] Header rejected: ProtocolVersion mismatch - received=%u expected=%u. "
				 "Server and client must run the same MassIrisReplication wire-format version."
			, ReceivedProtocolVersion, MassNetProtocolVersion);
		return nullptr;
	}
	Header->ProtocolVersion = ReceivedProtocolVersion;
	Header->TemplateId = Reader->ReadBits(32);
	Header->SchemaId = Reader->ReadBits(32);

	// Read template GUID + FlavorHash for client-side template-based spawning.
	Header->TemplateConfigGuid.A = Reader->ReadBits(32);
	Header->TemplateConfigGuid.B = Reader->ReadBits(32);
	Header->TemplateConfigGuid.C = Reader->ReadBits(32);
	Header->TemplateConfigGuid.D = Reader->ReadBits(32);
	Header->TemplateFlavorHash = Reader->ReadBits(32);

	// Read EntityNetID for actor-entity binding.
	const uint32 NetIDValue = Reader->ReadBits(32);
	if (NetIDValue != 0)
	{
		Header->EntityNetID = FMassNetworkID(NetIDValue);
	}

	// Read fragment type paths.
	// Clamp wire-supplied counts BEFORE Reserve/SetNumUninitialized so a hostile or buggy
	// peer can't trigger a multi-GB allocation per packet.
	const uint32 NumFragmentTypes = Reader->ReadBits(16);
	if (NumFragmentTypes > UE::MassNetWireLimits::MaxFragmentTypesPerHeader)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Factory] Header rejected: NumFragmentTypes=%u exceeds cap %u - likely corrupt or hostile peer."
			, NumFragmentTypes, UE::MassNetWireLimits::MaxFragmentTypesPerHeader);
		return nullptr;
	}
	Header->FragmentTypePaths.Reserve(NumFragmentTypes);
	for (uint32 FragIdx = 0; FragIdx < NumFragmentTypes; ++FragIdx)
	{
		const uint32 Len = Reader->ReadBits(16);
		if (Len > UE::MassNetWireLimits::MaxFragmentTypePathBytes)
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[Factory] Header rejected: fragment-type path Len=%u (entry %u/%u) exceeds cap %u."
				, Len, FragIdx, NumFragmentTypes, UE::MassNetWireLimits::MaxFragmentTypePathBytes);
			return nullptr;
		}
		TArray<uint8> Utf8Bytes;
		Utf8Bytes.SetNumUninitialized(Len);
		for (uint32 ByteIdx = 0; ByteIdx < Len; ++ByteIdx)
		{
			Utf8Bytes[ByteIdx] = static_cast<uint8>(Reader->ReadBits(8));
		}
		Header->FragmentTypePaths.Add(FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Utf8Bytes.GetData()), Len)));
	}

	// Read the armed payload-less scope markers, mirroring the write order above. A hostile list can only
	// arm rules the sender did not, which changes what this end classifies and lands on the SchemaId reject.
	const uint32 NumExtraScopes = Reader->ReadBits(16);
	if (NumExtraScopes > UE::MassNetWireLimits::MaxFragmentTypesPerHeader)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Factory] Header rejected: NumExtraScopes=%u exceeds cap %u - likely corrupt or hostile peer."
			, NumExtraScopes, UE::MassNetWireLimits::MaxFragmentTypesPerHeader);
		return nullptr;
	}
	Header->ExtraScopePaths.Reserve(NumExtraScopes);
	for (uint32 ScopeIdx = 0; ScopeIdx < NumExtraScopes; ++ScopeIdx)
	{
		const uint32 Len = Reader->ReadBits(16);
		if (Len > UE::MassNetWireLimits::MaxFragmentTypePathBytes)
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[Factory] Header rejected: scope-marker path Len=%u (entry %u/%u) exceeds cap %u."
				, Len, ScopeIdx, NumExtraScopes, UE::MassNetWireLimits::MaxFragmentTypePathBytes);
			return nullptr;
		}
		TArray<uint8> Utf8Bytes;
		Utf8Bytes.SetNumUninitialized(Len);
		for (uint32 ByteIdx = 0; ByteIdx < Len; ++ByteIdx)
		{
			Utf8Bytes[ByteIdx] = static_cast<uint8>(Reader->ReadBits(8));
		}
		Header->ExtraScopePaths.Add(FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Utf8Bytes.GetData()), Len)));
	}

	// Read the initial-only field blob. This MUST stay BEFORE the trailing IsOverflown() check
	// below: that check then covers a truncated blob (a stream that runs dry mid-read returns
	// nullptr, so a partial InitialFieldBlob is never applied to the entity). The cap check here
	// rejects an oversized declared length before allocation.
	const uint32 BlobLen = Reader->ReadBits(32);
	if (BlobLen > UE::MassNetWireLimits::MaxInitialBlobBytes)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Factory] Header rejected: InitialFieldBlob len=%u exceeds cap %u."
			, BlobLen, UE::MassNetWireLimits::MaxInitialBlobBytes);
		return nullptr;
	}
	Header->InitialFieldBlob.SetNumUninitialized(static_cast<int32>(BlobLen));
	for (uint32 ByteIdx = 0; ByteIdx < BlobLen; ++ByteIdx)
	{
		Header->InitialFieldBlob[ByteIdx] = static_cast<uint8>(Reader->ReadBits(8));
	}

	if (Reader->IsOverflown())
	{
		return nullptr;
	}

	return Header;
}

//----------------------------------------------------------------------//
//  Client-side instantiation
//----------------------------------------------------------------------//

UNetObjectFactory::FInstantiateResult UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader(
	const FInstantiateContext& Context
	, const UE::Net::FNetObjectCreationHeader* Header)
{
	using namespace UE::Net;

	const FMassNetCreationHeader* MassHeader =
		static_cast<const FMassNetCreationHeader*>(Header);

	// Resolve the world through the bridge's net driver - this is the correct
	// world for the connection, not the factory's outer (which may be transient).
	if (!ClientSubsystem)
	{
		UWorld* World = nullptr;
		if (UEngineReplicationBridge* EngineBridge = Cast<UEngineReplicationBridge>(Bridge))
		{
			if (UNetDriver* NetDriver = EngineBridge->GetNetDriver())
			{
				World = NetDriver->GetWorld();
			}
		}
		else
		{
			// Bridge is not a UEngineReplicationBridge (different bridge subclass): the net-driver
			// world-resolution path above is unavailable, so we fall through to GetWorld() below.
			// Log it so the fallback is visible - a null GetWorld() then silently returns empty.
			UE_LOGF(LogMassIrisReplication, Warning
				, "UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader: "
					 "Bridge is not a UEngineReplicationBridge (Bridge=%ls) - falling back to GetWorld() "
					 "for world resolution."
				, *GetNameSafe(Bridge));
		}
		if (!World)
		{
			World = GetWorld();
		}
		if (World)
		{
			ClientSubsystem = UWorld::GetSubsystem<UMassNetClientSubsystem>(World);
			UE_LOGF(LogMassIrisReplication, Log
				, "UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader: "
					 "Resolved ClientSubsystem from World=%ls NetSubsystem=%s"
				, *World->GetName(), ClientSubsystem ? "VALID" : "NULL");
		}
	}

	if (!ClientSubsystem)
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader: "
				 "No UMassNetClientSubsystem available. Bridge=%s"
			, Bridge ? "VALID" : "NULL");
		return FInstantiateResult();
	}

	// Look up / build the profile BEFORE creating the proxy UObject. A SchemaId-mismatch
	// rejection (BuildClientProfile returning null with non-empty FragmentTypePaths) must
	// avoid allocating a UMassNetGenericProxy at all - otherwise the proxy would be
	// registered with Iris and silently apply wrong bytes.
	TSharedPtr<const FMassNetReplicationProfile> Profile =
		ClientSubsystem->GetProfile(MassHeader->SchemaId);

	if (!Profile.IsValid() && MassHeader->FragmentTypePaths.Num() > 0)
	{
		Profile = ClientSubsystem->BuildClientProfile(MassHeader->SchemaId, MassHeader->FragmentTypePaths
			, MassHeader->ExtraScopePaths);
		UE_LOGF(LogMassIrisReplication, Log
			, "UMassNetObjectFactory: Built client profile from header FragmentTypes=%d SchemaId=0x%08X => %s"
			, MassHeader->FragmentTypePaths.Num(), MassHeader->SchemaId
			, Profile.IsValid() ? "SUCCESS" : "FAILED (rejected)");
	}

	// Hard reject: server sent fragment paths but we couldn't build a matching profile.
	// Either a layout mismatch between server and client builds, or a partial resolution
	// failure (missing module). Either way, return a null Instance - Iris records this
	// as a creation failure, no NetRefHandle is registered, no proxy UObject is created.
	//
	// Setting FailureDiagnosticMessage routes through UObjectReplicationBridge's
	// SetErrorDiagnostic, which `ensureMsgf(bSuppressCreateInstanceFailedEnsure, ...)` in
	// non-Shipping. We deliberately keep the ensure: a SchemaId mismatch or unresolvable
	// fragment-type path is a real bug (build skew, missing module, archetype divergence)
	// that should be loud during development. A consumer who runs intentionally mixed
	// client/server builds and finds the ensure-spam noisy can subclass
	// UObjectReplicationBridge and set bSuppressCreateInstanceFailedEnsure = true.
	if (!Profile.IsValid() && MassHeader->FragmentTypePaths.Num() > 0)
	{
		FInstantiateResult Result;
		Result.FailureDiagnosticMessage = FString::Printf(
			TEXT("MassIrisReplication: SchemaId 0x%08X rejected. Either fragment layout differs "
				 "between server and client builds, or one or more fragment type paths could not "
				 "be resolved on the client. See preceding [Subsystem] BuildClientProfile log lines.")
			, MassHeader->SchemaId);
		return Result;
	}

	// Hard reject the empty-FragmentTypePaths path symmetrically. Reaching here with no
	// paths means the server's own profile was invalid (CreateAndFillHeader emits empty
	// paths when Proxy->Profile is invalid). Without this guard, the proxy would be
	// allocated, registered with Iris, and then early-return from PostInstantiation, leaking
	// an Iris FNetRefHandle until DetachedFromReplication eventually fired. Returning a
	// FailureDiagnosticMessage ensures Iris records a creation failure and no handle is
	// allocated.
	//
	// Same ensureMsgf-in-non-Shipping behavior as the schema-mismatch path above -
	// FailureDiagnosticMessage trips UObjectReplicationBridge::SetErrorDiagnostic which
	// routes through ensureMsgf(bSuppressCreateInstanceFailedEnsure, ...). Empty paths means
	// the server shipped a broken proxy and the ensure is the intended diagnostic. Suppress
	// via the bridge subclass flag if the team's workflow routinely produces it.
	if (!Profile.IsValid())
	{
		FInstantiateResult Result;
		Result.FailureDiagnosticMessage = FString::Printf(
			TEXT("MassIrisReplication: SchemaId 0x%08X rejected. Server sent empty FragmentTypePaths - "
				 "the server's profile was invalid at CreateAndFillHeader time. Investigate the source "
				 "archetype on the server.")
			, MassHeader->SchemaId);
		return Result;
	}

	// Create a proxy directly (not from pool). ClientSubsystem is the outer - proxy
	// lifetime is rooted there until DetachedFromReplication marks it as garbage.
	UMassNetGenericProxy* Proxy = NewObject<UMassNetGenericProxy>(ClientSubsystem);
	if (!Proxy)
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader: "
				 "Failed to create proxy for TemplateId=%u SchemaId=%u"
			, MassHeader->TemplateId, MassHeader->SchemaId);
		return FInstantiateResult();
	}

	Proxy->InitForSchema(Profile, MassHeader->TemplateId);

	// Store template GUID on the proxy for template-based spawning in PostInstantiation.
	Proxy->TemplateConfigGuid = MassHeader->TemplateConfigGuid;
	Proxy->TemplateFlavorHash = MassHeader->TemplateFlavorHash;
	Proxy->EntityNetID = MassHeader->EntityNetID;
	Proxy->InitialFieldBlob = MassHeader->InitialFieldBlob;

	UE_LOGF(LogMassIrisReplication, Verbose
		, "UMassNetObjectFactory: Created client proxy for Handle=%ls "
			 "TemplateId=%u SchemaId=%u"
		, *Context.Handle.ToString(), MassHeader->TemplateId
		, MassHeader->SchemaId);

	FInstantiateResult Result;
	Result.Instance = Proxy;
	Result.Flags = EReplicationBridgeCreateNetRefHandleResultFlags::AllowDestroyInstanceFromRemote;
	return Result;
}

void UMassNetObjectFactory::PostInstantiation(const FPostInstantiationContext& Context)
{
	UMassNetGenericProxy* Proxy = Cast<UMassNetGenericProxy>(Context.Instance);
	if (!Proxy || !ClientSubsystem)
	{
		return;
	}

	if (!Proxy->Profile.IsValid())
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "UMassNetObjectFactory::PostInstantiation: "
				 "Profile is not valid for TemplateId=%u - cannot spawn client entity."
			, Proxy->TemplateId);
		return;
	}

	// Try template-based spawning first. This gives the full entity composition
	// (all fragments, shared fragments, chunk fragments, tags) from the entity
	// template that was built from the same MassEntityConfig on both server and client.
	// This is critical for client-side processors like the ISM renderer to work.
	bool bSpawnedFromTemplate = false;
	if (Proxy->TemplateConfigGuid.IsValid())
	{
		UWorld* World = ClientSubsystem->GetWorld();
		UMassSpawnerSubsystem* SpawnerSub = World ? World->GetSubsystem<UMassSpawnerSubsystem>() : nullptr;
		if (SpawnerSub)
		{
			// Reconstruct the FMassEntityTemplateID from the raw GUID + FlavorHash
			// that were serialized in the creation header.
			const FMassEntityTemplateID BaseID = FMassEntityTemplateIDFactory::Make(Proxy->TemplateConfigGuid);
			// TemplateFlavorHash is uint32 but MakeFlavor takes int32. A high-bit hash looks like
			// it goes negative through this cast, but the round-trip is value-preserving: the server
			// produced the flavor by casting the same uint32 to int32 identically, so the bit pattern
			// is preserved end-to-end and the same FMassEntityTemplateID is reconstructed.
			const FMassEntityTemplateID TemplateID = (Proxy->TemplateFlavorHash != 0)
				? FMassEntityTemplateIDFactory::MakeFlavor(BaseID, static_cast<int32>(Proxy->TemplateFlavorHash))
				: BaseID;

			if (TemplateID.IsValid())
			{
				// Verify the template is registered on this client before attempting to spawn.
				// Templates are registered from the same config assets during level load on both
				// server and client, so they should be available. If not, fall back to profile-based spawning.
				const FMassEntityTemplate* EntityTemplate = SpawnerSub->GetMassEntityTemplate(TemplateID);
				if (EntityTemplate && EntityTemplate->IsValid())
				{
					TArray<FMassEntityHandle> SpawnedEntities;
					// Spawning from inside the Iris factory callback is safe for the same reason
					// spawning from a processor is: SpawnEntities returns an FEntityCreationContext
					// that DEFERS fragment-observer (Add) notifications until it is released. While
					// CreationContext is held below, no observer runs against the half-built entity.
					TSharedPtr<FMassEntityManager::FEntityCreationContext> CreationContext =
						SpawnerSub->SpawnEntities(*EntityTemplate, 1, SpawnedEntities);

					if (SpawnedEntities.Num() > 0)
					{
						Proxy->ClientEntityHandle = SpawnedEntities[0];
						bSpawnedFromTemplate = true;

						// Remove simulation tags from client entities to prevent client-side processors
						// from overwriting replicated state. The set of tags lives in a process-wide
						// FMassNetSimulationTagRegistry - the MassIrisReplication core registers
						// FMassCodeDrivenMovementTag itself, downstream gameplay modules add their own
						// (StateTree-driven AI, animation, abilities) from their StartupModule.
						{
							const FMassNetSimulationTagRegistry& SimTagRegistry = FMassNetSimulationTagRegistry::Get();
							const TConstArrayView<const UScriptStruct*> RegisteredTags = SimTagRegistry.GetTags();

							if (RegisteredTags.Num() > 0)
							{
								UMassEntitySubsystem* MassSub = World->GetSubsystem<UMassEntitySubsystem>();
								if (MassSub && MassSub->GetEntityManager().IsEntityValid(Proxy->ClientEntityHandle))
								{
									FMassEntityManager& EM = MassSub->GetMutableEntityManager();
									// The descriptor is built once per registry-tag-set change and cached at
									// file scope (see UE::MassNetSimTagCache) - not rebuilt per entity/connection.
									const FMassArchetypeCompositionDescriptor& SimTags = UE::MassNetSimTagCache::GetSimTagsToStrip(RegisteredTags, SimTagRegistry.GetGeneration());
									// The strip runs while CreationContext (declared above, still in scope here)
									// is OPEN, so the spawned entity is observed in its FINAL, sim-tags-stripped
									// composition - the deferred Add-observer notification fires once for that
									// final composition. No add-then-remove observer pair fires for the stripped
									// tags, which is the intended outcome: client entities must not run sim
									// processors, and any add observer for those tags would do server-only setup.
									EM.RemoveCompositionFromEntity(Proxy->ClientEntityHandle, SimTags);
								}
							}
						}

						UE_LOGF(LogMassIrisReplication, Log
							, "UMassNetObjectFactory::PostInstantiation: "
								 "Spawned client entity FROM TEMPLATE Index=%d Serial=%d "
								 "TemplateId=%u SchemaId=0x%08X TemplateGuid=%ls"
							, Proxy->ClientEntityHandle.Index, Proxy->ClientEntityHandle.SerialNumber
							, Proxy->TemplateId, Proxy->Profile->SchemaId
							, *Proxy->TemplateConfigGuid.ToString());
					}
					else
					{
						UE_LOGF(LogMassIrisReplication, Warning
							, "UMassNetObjectFactory::PostInstantiation: "
								 "SpawnEntities returned 0 entities for TemplateGuid=%ls"
							, *Proxy->TemplateConfigGuid.ToString());
					}
				}
				else
				{
					UE_LOGF(LogMassIrisReplication, Warning
						, "UMassNetObjectFactory::PostInstantiation: "
							 "Template not found in registry for TemplateGuid=%ls "
							 "- falling back to profile-based spawning."
						, *Proxy->TemplateConfigGuid.ToString());
				}
			}
		}
		else
		{
			UE_LOGF(LogMassIrisReplication, Log
				, "UMassNetObjectFactory::PostInstantiation: "
					 "UMassSpawnerSubsystem not available - falling back to profile-based spawning.");
		}
	}

	// Fallback: spawn from the replication profile (replicated fragment types only).
	// This creates an entity with only the replicated fragments - no shared fragments,
	// chunk fragments, or tags. Client-side processors that depend on the full template
	// composition (e.g., ISM renderer) will not work with this entity.
	if (!bSpawnedFromTemplate)
	{
		Proxy->ClientEntityHandle = ClientSubsystem->SpawnClientEntity(*Proxy->Profile);

		if (Proxy->ClientEntityHandle.IsValid())
		{
			UE_LOGF(LogMassIrisReplication, Log
				, "UMassNetObjectFactory::PostInstantiation: "
					 "Spawned client entity FROM PROFILE (fallback) Index=%d Serial=%d "
					 "TemplateId=%u SchemaId=0x%08X"
				, Proxy->ClientEntityHandle.Index, Proxy->ClientEntityHandle.SerialNumber
				, Proxy->TemplateId, Proxy->Profile->SchemaId);
		}
	}

	if (Proxy->ClientEntityHandle.IsValid())
	{
		// Apply the initial-only (ReplicateOnce) fields once, from the creation header. Header data is
		// already deserialized (unlike the per-frame ReplicatedStateBuffer), so this is safe here.
		//
		// The size-equality check gates the apply, NOT a blob-non-empty test. An aborted/truncated
		// server pack ships an EMPTY blob (see CreateAndFillHeader's bAbortPack reset) while the
		// client profile still expects InitialOnlySize > 0; gating on Num() > 0 would silently skip
		// that case with no diagnostic. Checking size-equality first logs both directions and only
		// then admits the apply.
		//
		// NOTE: when the server packs a blob for an entity that was invalid at pack time, the blob is
		// all zeros (SetNumZeroed, no live data copied). Those zeros are applied over whatever the
		// template spawn wrote into the initial-only fields - so a ReplicateOnce property on a
		// fragment with a meaningful non-zero default lands at zero on the client in that edge case.
		// Anyone adding a ReplicateOnce field to such a fragment should be aware the wire value wins.
		if (Proxy->Profile.IsValid())
		{
			if (Proxy->InitialFieldBlob.Num() != static_cast<int32>(Proxy->Profile->InitialOnlySize))
			{
				// Covers both a truncated/aborted server pack (short or empty blob vs nonzero expected)
				// and any other size disagreement. Applying a partial blob would leave initial-only
				// fields half-written, so reject the whole apply. The per-property bounds check below
				// stays as defense in depth.
				UE_LOGF(LogMassIrisReplication, Warning
					, "[Factory] PostInstantiation: initial-blob size mismatch - blob %d bytes, profile expects %u. "
						 "Skipping initial-only apply for TemplateId=%u SchemaId=0x%08X."
					, Proxy->InitialFieldBlob.Num(), Proxy->Profile->InitialOnlySize
					, Proxy->TemplateId, Proxy->Profile->SchemaId);
			}
			else if (Proxy->Profile->InitialOnlySize > 0)
			{
				UWorld* World = ClientSubsystem->GetWorld();
				UMassEntitySubsystem* MassSub = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
				if (MassSub && MassSub->GetEntityManager().IsEntityValid(Proxy->ClientEntityHandle))
				{
					FMassEntityManager& EM = MassSub->GetMutableEntityManager();
					const FMassEntityView EntityView(EM, Proxy->ClientEntityHandle);
					const uint8* BlobData = Proxy->InitialFieldBlob.GetData();
					const int32 BlobNum = Proxy->InitialFieldBlob.Num();
					uint32 BlobOffset = 0;
					bool bAbortApply = false;
					for (const FMassNetFragmentFieldDesc& FragDesc : Proxy->Profile->Fragments)
					{
						if (bAbortApply)
						{
							break;   // outer-loop abort, mirrors the server pack guard
						}
						uint8* FragmentData = EntityView.GetFragmentDataStruct(FragDesc.FragmentType).GetMemory();
						for (const FProperty* Prop : FragDesc.InitialOnlyProperties)
						{
							const uint32 Size = static_cast<uint32>(Prop->GetSize());
							if (BlobOffset + Size > static_cast<uint32>(BlobNum))
							{
								UE_LOGF(LogMassIrisReplication, Warning
									, "[Factory] PostInstantiation: initial-blob overrun at %u (size %u, blob %d). Aborting apply."
									, BlobOffset, Size, BlobNum);
								bAbortApply = true;
								break;
							}
							if (FragmentData)
							{
								void* Dst = Prop->ContainerPtrToValuePtr<void>(FragmentData);
								FMemory::Memcpy(Dst, BlobData + BlobOffset, Size);
							}
							BlobOffset += Size;
						}
					}
				}
			}
		}

		// Do NOT apply state here - Iris has not yet deserialized ReplicatedStateBuffer.
		// PostInstantiation fires BEFORE Iris applies the initial state.
		// The first real state will be applied by TickClientProxies on the next frame.
		ClientSubsystem->RegisterClientProxy(Proxy);

		// Actor-rep concerns (MassReplicationSubsystem registration + FMassNetworkIDFragment
		// NetID write for MassAgentComponent binding) live in the
		// MassIrisRepresentationReplication companion plugin. If that plugin isn't loaded,
		// the delegate has no subscribers and replication of fragments still works - actor
		// binding is simply absent.
		ClientSubsystem->OnClientProxyAttached.Broadcast(Proxy);
	}
	else
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "UMassNetObjectFactory::PostInstantiation: "
				 "Failed to spawn client entity for TemplateId=%u SchemaId=0x%08X"
			, Proxy->TemplateId, Proxy->Profile->SchemaId);
	}
}

//----------------------------------------------------------------------//
//  Detach / cleanup (CLIENT)
//----------------------------------------------------------------------//

void UMassNetObjectFactory::DetachedFromReplication(
	const FDetachContext& Context
	, const TOptional<FSubObjectDetachContext>& SubObjectContext)
{
	using namespace UE::Net;

	UMassNetGenericProxy* Proxy = Cast<UMassNetGenericProxy>(Context.DetachedInstance);
	if (!Proxy)
	{
		return;
	}

	UE_LOGF(LogMassIrisReplication, Log
		, "UMassNetObjectFactory::DetachedFromReplication: "
			 "Proxy=%ls Reason=%ls ClientEntity=%s NetID=%u"
		, *GetNameSafe(Proxy), LexToString(Context.Reason)
		, Proxy->ClientEntityHandle.IsValid() ? "VALID" : "NONE"
		, Proxy->EntityNetID.IsValid() ? Proxy->EntityNetID.GetValue() : 0);

	// Clean up MassReplicationSubsystem registration BEFORE destroying entity. The companion
	// plugin's handler calls ResetEntityIfValid which prevents the check(!EntityInfo->Entity
	// .IsSet()) crash on re-relevancy. Broadcast must happen before ClientSubsystem may go away.
	if (ClientSubsystem)
	{
		ClientSubsystem->OnClientProxyDetached.Broadcast(Proxy);
	}

	// Destroy the client-side Mass entity if one was spawned.
	if (Proxy->ClientEntityHandle.IsValid() && ClientSubsystem)
	{
		ClientSubsystem->DestroyClientEntity(Proxy->ClientEntityHandle);
		ClientSubsystem->UnregisterClientProxy(Proxy);
	}

	// Client-side proxies created in InstantiateReplicatedObjectFromHeader
	// are not pool-managed, so we just mark them as garbage.
	Proxy->Reset();
	Proxy->MarkAsGarbage();
}

//----------------------------------------------------------------------//
//  World info (spatial filtering)
//----------------------------------------------------------------------//

TOptional<UNetObjectFactory::FWorldInfoData> UMassNetObjectFactory::GetWorldInfo(
	const FWorldInfoContext& Context) const
{
	const UMassNetGenericProxy* Proxy = Cast<UMassNetGenericProxy>(Context.Instance);
	if (!Proxy)
	{
		return NullOpt;
	}

	FWorldInfoData Data;
	Data.WorldLocation = Proxy->WorldLocation;
	// CullDistance is the per-trait value set via UMassNetReplicationTrait::ReplicationConfig.
	// A trait value of 0 means "unset" - substitute the grid filter's configured default here.
	// Nothing downstream maps 0 -> default: UObjectReplicationBridge::UpdateRootObjectWorldInfo
	// forwards this value verbatim, FWorldLocations::SetObjectInfo stores it as-is, and
	// UNetObjectGridWorldLocFilter::UpdateObjectInfo applies it directly (the DefaultCullDistance
	// seed in UNetObjectGridFilter::AddCellInfoForObject is immediately overwritten by it). So a
	// forwarded 0 yields a zero-radius cull box and the proxy is never relevant to any viewer.
	const float TraitCullDistance = Proxy->ReplicationConfig.CullDistance;
	Data.CullDistance = TraitCullDistance > 0.f
		? TraitCullDistance
		: GetDefault<UNetObjectGridFilterConfig>()->DefaultCullDistance;

	UE_LOGF(LogMassIrisReplication, VeryVerbose
		, "[Factory::GetWorldInfo] Proxy=%ls Loc=%ls CullDistance=%.1f"
		, *GetNameSafe(Proxy), *Data.WorldLocation.ToCompactString(), Data.CullDistance);

	return Data;
}

//----------------------------------------------------------------------//
//  Poll frequency
//----------------------------------------------------------------------//

float UMassNetObjectFactory::GetPollFrequency(
	UE::Net::FNetRefHandle RootObjectHandle
	, UObject* RootObjectInstance)
{
	const UMassNetGenericProxy* Proxy = Cast<UMassNetGenericProxy>(RootObjectInstance);
	// GetPollFrequency is called on the server poll path; ServerSubsystem is the expected
	// owner of the world reference. Fall back to ClientSubsystem on a listen-server world
	// where the factory hook may be invoked from the client-side scope.
	UWorld* World = ServerSubsystem
		? ServerSubsystem->GetWorld()
		: (ClientSubsystem ? ClientSubsystem->GetWorld() : nullptr);
	if (!Proxy || !World)
	{
		return DefaultMassNetPollFrequency;
	}
	UMassEntitySubsystem* MassSub = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (!MassSub)
	{
		return DefaultMassNetPollFrequency;
	}

	const FMassEntityManager& EM = MassSub->GetEntityManager();
	if (!EM.IsEntityValid(Proxy->EntityHandle))
	{
		return DefaultMassNetPollFrequency;
	}

	// Read the visualization-side viewer-info fragment (added by MassLOD/visualization
	// traits via FMassDistanceLODProcessorTag). Carries the closest-viewer squared distance.
	float ClosestDistSq = -1.0f;
	if (const FMassViewerInfoFragment* LODViewerInfo =
		EM.GetFragmentDataPtr<FMassViewerInfoFragment>(Proxy->EntityHandle))
	{
		// ClosestViewerDistanceSq is produced by the LOD processors, which have no declared
		// ordering relative to this poll callback - so the value read here may be one frame
		// stale. That staleness is acceptable for poll-frequency throttling at crowd scale: a
		// one-frame-late distance only nudges the chosen poll rate, never correctness.
		ClosestDistSq = LODViewerInfo->ClosestViewerDistanceSq;
	}

	if (ClosestDistSq < 0.0f || ClosestDistSq >= FLT_MAX)
	{
		return DefaultMassNetPollFrequency;
	}

	if (ClosestDistSq <= NearDistanceSqThreshold)
	{
		return DefaultMassNetPollFrequency;
	}
	if (ClosestDistSq <= MidDistanceSqThreshold)
	{
		return MidRateMassNetPollFrequency;
	}
	return LowRateMassNetPollFrequency;
}

//----------------------------------------------------------------------//
//  Root-object replication params
//----------------------------------------------------------------------//

void UMassNetObjectFactory::FillRootObjectReplicationParams(
	const UE::Net::FRootObjectReplicationParamsContext& Context
	, UE::Net::FRootObjectReplicationParams& OutParams)
{
	// Proxy-per-entity replication params. Iris calls this from the params-less
	// StartReplicatingRootObject(Instance, FactoryId) overload. These values intentionally mirror the
	// FRootObjectReplicationParams that UMassNetRegistrationProcessor currently passes inline to the
	// deprecated explicit-params overload, so a future migration to the params-less path is
	// behaviour-preserving. On that migration the processor should drop both the deprecated overload
	// AND its post-registration RepSys->SetStaticPriority() call (now supplied here), but KEEP its
	// SetPrioritizer() call (see the PrioritizerProfile note below). Context.Reason (StartReplication
	// vs StartReplayRecording) is intentionally ignored - proxies need the same spatial setup for both.

	// Track world location every poll so GetWorldInfo can feed FWorldLocations for the spatial
	// grid filter.
	OutParams.bNeedsWorldLocationUpdate = true;

	// 0 = poll every frame. Dirtiness is push-model (MARK_PROPERTY_DIRTY in
	// UMassNetGenericProxy::CommitStateForReplication), so per-frame polling is cheap.
	OutParams.PollFrequency = 0.0f;

	// UEngineReplicationBridge's default ShouldSpatialize only opts AActor subclasses into the
	// spatial filter. UMassNetGenericProxy is a UObject, so without an explicit filter our proxies
	// would track world location and use the spatial prioritizer but get NO spatial filter - the
	// per-object cull distance we feed via GetWorldInfo would sit in FWorldLocations unused. Opt in
	// explicitly to the bridge's configured default spatial filter (DefaultSpatialFilterName, "Spatial"
	// by default -> UNetObjectGridWorldLocFilter). Read it from the bridge rather than hardcoding so a
	// project that overrides the config in its own .ini still gets the right filter, matching
	// UNetActorFactory::FillRootObjectReplicationParams.
	OutParams.bUseExplicitDynamicFilter = true;
	OutParams.ExplicitDynamicFilterName = Bridge ? Bridge->GetDefaultSpatialFilterName() : FName(TEXT("Spatial"));

	// Per-trait static priority, when the proxy carries one (FMassNetReplicationConfig::StaticPriority,
	// populated by the registration processor from FMassNetSchemaFragment). A value <= 0 leaves the
	// bridge to fall back to the spatial prioritizer (driven by bNeedsWorldLocationUpdate above).
	//
	// NOTE: FRootObjectReplicationParams carries StaticPriority but has NO field for a named
	// prioritizer, so the trait's PrioritizerProfile branch (FMassNetReplicationConfig::PrioritizerProfile)
	// is intentionally NOT handled here - it cannot be encoded in these params. The registration
	// processor applies it via a post-registration RepSys->SetPrioritizer(); that step must REMAIN
	// even after a migration to the params-less path. Only StaticPriority moves into these params.
	if (const UMassNetGenericProxy* Proxy = Cast<UMassNetGenericProxy>(Context.Object))
	{
		if (Proxy->ReplicationConfig.StaticPriority > 0.f)
		{
			OutParams.StaticPriority = Proxy->ReplicationConfig.StaticPriority;
		}
	}
	else
	{
		// This factory only ever manages UMassNetGenericProxy instances; a different type here means
		// a registration mismatch. Fall through with the spatial defaults above, but surface it.
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Factory] FillRootObjectReplicationParams: object %ls is not a UMassNetGenericProxy; "
				 "applying default proxy-per-entity params without per-trait static priority."
			, *GetNameSafe(Context.Object));
	}
}
