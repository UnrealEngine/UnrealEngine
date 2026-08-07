// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetClientSubsystem.h"
#include "MassNetProxy.h"
#include "MassNetProfile.h"
#include "MassNetProfileBuilder.h"
#include "MassNetFragmentSerializer.h"
#include "MassNetworkSubsystem.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/EntityElementTypes.h"   // FMassFragment (base-class guard in BuildClientProfile)
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetClientSubsystem)

bool UMassNetClientSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World)
	{
		return false;
	}
	// Client-side concerns run on real clients and on listen servers (the listen-server
	// world simulates both roles). Dedicated server worlds use UMassNetServerSubsystem only.
	const ENetMode NetMode = World->GetNetMode();
	return NetMode == NM_Client || NetMode == NM_ListenServer;
}

void UMassNetClientSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	ReloadCompleteHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddUObject(
		this, &UMassNetClientSubsystem::OnReloadComplete);
#endif

	// Register as NetID -> Entity provider so the UMassAgentSubsystem actor binding path can
	// resolve MassIrisReplication-spawned client entities through the neutral coordinator (UMassNetworkSubsystem).
	if (UMassNetworkSubsystem* NetworkSub = Collection.InitializeDependency<UMassNetworkSubsystem>())
	{
		NetworkSub->RegisterProvider(this);
	}
}

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
void UMassNetClientSubsystem::OnReloadComplete(EReloadCompleteReason /*Reason*/)
{
	UE_LOG(LogMassIrisReplication, Warning
		, TEXT("[ClientSubsystem] OnReloadComplete: flushing %d profile(s). Existing proxies still "
			 "hold the stale layout; a client restart is required for full correctness.")
		, ProfileRegistry.Num());
	ProfileRegistry.Empty();
}
#endif

void UMassNetClientSubsystem::Deinitialize()
{
	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[ClientSubsystem] Deinitialize: ClientProxies=%d, Profiles=%d, NetIDBindings=%d")
		, ClientProxies.Num(), ProfileRegistry.Num(), NetIDToEntity.Num());

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadCompleteHandle);
#endif

	// Broadcast per-NetID unbinds before dropping the map and before UnregisterProvider so
	// consumers caching NetID->Entity (UMassAgentSubsystem via UMassNetworkSubsystem's
	// OnEntityUnbound delegate, plus any future provider-aware listener) see the lifecycle
	// ending. Lookup is consolidated with UnregisterProvider - single GetSubsystem call.
	if (UMassNetworkSubsystem* NetworkSub = UWorld::GetSubsystem<UMassNetworkSubsystem>(GetWorld()))
	{
		for (const TPair<FMassNetworkID, FMassEntityHandle>& KV : NetIDToEntity)
		{
			if (KV.Value.IsSet())
			{
				NetworkSub->NotifyEntityUnbound(KV.Key, KV.Value);
			}
		}
		NetworkSub->UnregisterProvider(this);
	}
	NetIDToEntity.Empty();

	// Iterate a snapshot. DestroyClientEntity is inert against ClientProxies today (client
	// entities don't carry FMassNetReplicationFragment, so UMassNetDeregistrationObserver
	// doesn't fire and doesn't touch ClientProxies). Any future change that puts the rep
	// fragment on client entities would corrupt this iteration.
	TArray<TObjectPtr<UMassNetGenericProxy>> ClientProxiesSnapshot = ClientProxies;
	for (UMassNetGenericProxy* Proxy : ClientProxiesSnapshot)
	{
		if (Proxy && Proxy->ClientEntityHandle.IsValid())
		{
			DestroyClientEntity(Proxy->ClientEntityHandle);
			Proxy->ClientEntityHandle = FMassEntityHandle();
		}
	}
	ClientProxies.Empty();
	ProfileRegistry.Empty();

	Super::Deinitialize();
}

// - IMassNetEntityProvider / NetID binding -

FMassEntityHandle UMassNetClientSubsystem::FindEntityByNetID(FMassNetworkID NetID) const
{
	if (!NetID.IsValid())
	{
		return FMassEntityHandle();
	}
	if (const FMassEntityHandle* Found = NetIDToEntity.Find(NetID))
	{
		return *Found;
	}
	return FMassEntityHandle();
}

void UMassNetClientSubsystem::BindEntityToNetID(FMassNetworkID NetID, FMassEntityHandle Entity)
{
	if (!NetID.IsValid() || !Entity.IsSet())
	{
		return;
	}
	NetIDToEntity.Add(NetID, Entity);
	if (UMassNetworkSubsystem* NetworkSub = UWorld::GetSubsystem<UMassNetworkSubsystem>(GetWorld()))
	{
		NetworkSub->NotifyEntityBound(NetID, Entity);
	}
	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[ClientSubsystem] BindEntityToNetID: NetID=%u Entity=[%d:%d]")
		, NetID.GetValue(), Entity.Index, Entity.SerialNumber);
}

void UMassNetClientSubsystem::UnbindNetID(FMassNetworkID NetID, FMassEntityHandle ExpectedEntity)
{
	if (!NetID.IsValid())
	{
		return;
	}

	// Staleness gate: Iris can deliver a delayed DetachedFromReplication for ProxyA after
	// the same NetID has already been re-bound to ProxyB (out-of-range -> in-range cycle).
	// If the stored entity no longer matches the caller's expectation, the binding belongs
	// to a fresher proxy and must not be removed. ExpectedEntity.IsSet() == false disables
	// the gate (force-remove path, currently unused).
	const FMassEntityHandle* Found = NetIDToEntity.Find(NetID);
	if (!Found)
	{
		return;
	}
	if (ExpectedEntity.IsSet() && *Found != ExpectedEntity)
	{
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[ClientSubsystem] UnbindNetID: NetID=%u - stored Entity=[%d:%d] != Expected=[%d:%d]; "
				 "skipping (stale detach against re-bound entity)")
			, NetID.GetValue()
			, Found->Index, Found->SerialNumber
			, ExpectedEntity.Index, ExpectedEntity.SerialNumber);
		return;
	}

	const FMassEntityHandle Removed = *Found;
	NetIDToEntity.Remove(NetID);

	if (Removed.IsSet())
	{
		if (UMassNetworkSubsystem* NetworkSub = UWorld::GetSubsystem<UMassNetworkSubsystem>(GetWorld()))
		{
			NetworkSub->NotifyEntityUnbound(NetID, Removed);
		}
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[ClientSubsystem] UnbindNetID: NetID=%u Entity=[%d:%d]")
			, NetID.GetValue(), Removed.Index, Removed.SerialNumber);
	}
}

// - Client Entity Management -

TSharedPtr<const FMassNetReplicationProfile> UMassNetClientSubsystem::BuildClientProfile(
	FMassNetSchemaId SchemaId, const TArray<FString>& FragmentTypePaths)
{
	// Check if we already have this profile.
	if (TSharedPtr<const FMassNetReplicationProfile> Existing = GetProfile(SchemaId))
	{
		return Existing;
	}

	if (FragmentTypePaths.IsEmpty())
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ClientSubsystem] BuildClientProfile: No fragment type paths for SchemaId=0x%08X")
			, SchemaId);
		return nullptr;
	}

	// Resolve UScriptStruct* from path names.
	TArray<FMassNetFragmentFieldDesc> ReplicatedFragments;
	ReplicatedFragments.Reserve(FragmentTypePaths.Num());

	// Same exclusions snapshot the server uses, so per-property NotReplicated / ReplicateOnce
	// classification matches and the rebuilt SchemaId agrees by construction (a divergent INI is
	// caught by the SchemaId reject below, not silently mis-applied). No whole-fragment skip here:
	// the server already filtered FragmentTypePaths, so a whole-excluded fragment's path is absent.
	const FMassNetReplicationExclusions& Exclusions = FMassNetReplicationExclusions::GetProjectDefault();

	for (const FString& Path : FragmentTypePaths)
	{
		UScriptStruct* FragmentType = FindObject<UScriptStruct>(nullptr, *Path);
		if (!FragmentType)
		{
#if UE_BUILD_SHIPPING
			// Shipping clients must not perform a server-path-driven synchronous LoadObject: a hostile
			// or compromised server could otherwise force arbitrary package loads on the GT net-receive
			// path. Fragment UScriptStructs are native and always resident, so a miss here means a bad
			// or hostile header - leave FragmentType null and let the rejection below handle it.
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ClientSubsystem] BuildClientProfile: Fragment type '%s' not resident; LoadObject "
					 "fallback is disabled on shipping clients - rejecting profile for SchemaId=0x%08X.")
				, *Path, SchemaId);
#else
			// Non-shipping: the package isn't already loaded, so LoadObject is a synchronous disk load
			// on the GT net-receive path. If the package isn't resident this stalls the frame. Log it
			// loudly so the hitch is attributable. Kept for dev/content-iteration convenience only.
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ClientSubsystem] BuildClientProfile: Fragment type '%s' not resident; falling back to "
					 "synchronous LoadObject on the net-receive path (may stall the frame).")
				, *Path);
			FragmentType = LoadObject<UScriptStruct>(nullptr, *Path);
#endif
		}
		if (!FragmentType)
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ClientSubsystem] BuildClientProfile: Failed to resolve fragment type '%s'")
				, *Path);
			continue;
		}

		// Defense-in-depth: fragment type paths arrive over the wire. A well-behaved server only ever
		// sends FMassFragment-derived types (its profile is built from FMassFragmentBitSet), so a
		// non-fragment here means a corrupt or hostile header. Reject the whole profile rather than feed
		// an arbitrary UScriptStruct - and a synchronously loaded one - to CreateArchetype.
		//
		// Reject-all (return nullptr), not skip-one (continue): unlike the resolve-failure path above -
		// which continues so it can log EVERY unresolved type before the eventual SchemaId-mismatch
		// reject - a non-fragment path is a corruption/hostile signal, and a profile missing any
		// fragment could never match the server's SchemaId anyway, so there is nothing to salvage.
		if (!FragmentType->IsChildOf(FMassFragment::StaticStruct()))
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[ClientSubsystem] BuildClientProfile: resolved type '%s' is not a FMassFragment - "
					 "rejecting profile for SchemaId=0x%08X.")
				, *Path, SchemaId);
			return nullptr;
		}

		// Scan fragment payload the same way the server does (POD UPROPERTYs minus CPF_RepSkip,
		// matching UE's FRepLayout convention for struct members; or a custom serializer).
		FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(FragmentType, Exclusions);
		if (Desc.Properties.Num() > 0 || Desc.InitialOnlyProperties.Num() > 0 || Desc.Serializer != nullptr)
		{
			// Share the per-fragment audit-log format with the server build path so client-
			// and server-side diagnostics carry the same (name, CPP type, size) triple.
			FMassNetProfileBuilder::LogReplicatedFragmentSummary(TEXT("ClientSubsystem.BuildClientProfile"), FragmentType, Desc);
			ReplicatedFragments.Add(MoveTemp(Desc));
		}
	}

	if (ReplicatedFragments.IsEmpty())
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ClientSubsystem] BuildClientProfile: No replicated fragments resolved for SchemaId=0x%08X")
			, SchemaId);
		return nullptr;
	}

	// Build the profile.
	TSharedPtr<FMassNetReplicationProfile> Profile = MakeShared<FMassNetReplicationProfile>();
	Profile->Fragments = MoveTemp(ReplicatedFragments);
	Profile->SchemaId = FMassNetProfileBuilder::ComputeSchemaId(Profile->Fragments);

	// Hard reject on SchemaId mismatch. A mismatch means client and server have incompatible
	// fragment layouts OR the client failed to resolve some of the wire fragment type paths
	// (the resulting partial profile hashes differently). Either way, applying the bytes
	// would silently corrupt state. Refuse to build instead of warn-and-fall-through.
	if (Profile->SchemaId != SchemaId)
	{
		UE_LOG(LogMassIrisReplication, Error
			, TEXT("[ClientSubsystem] BuildClientProfile: SchemaId mismatch - server=0x%08X client=0x%08X. "
				 "Refusing to build profile; client and server have incompatible fragment layouts "
				 "(or one or more fragment types failed to resolve on this client - see preceding "
				 "'Failed to resolve fragment type' warnings).")
			, SchemaId, Profile->SchemaId);
		return nullptr;
	}

	uint32 TotalSize = 0;
	for (const FMassNetFragmentFieldDesc& Desc : Profile->Fragments)
	{
		TotalSize += Desc.TotalFieldSize;
	}
	Profile->TotalReplicatedSize = TotalSize;

	// Build slot layout via the canonical helper so server and client stay in lockstep.
	FMassNetProfileBuilder::BuildSlotLayout(*Profile);

	RegisterProfile(Profile);

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[ClientSubsystem] BuildClientProfile: Built client profile SchemaId=0x%08X, %d fragments, SlotSize=%u")
		, Profile->SchemaId, Profile->Fragments.Num(), Profile->SlotSize);

	return Profile;
}

FMassEntityHandle UMassNetClientSubsystem::SpawnClientEntity(const FMassNetReplicationProfile& Profile)
{
	UWorld* World = GetWorld();
	UMassEntitySubsystem* MassSub = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (!MassSub)
	{
		UE_LOG(LogMassIrisReplication, Error
			, TEXT("[ClientSubsystem] SpawnClientEntity: UMassEntitySubsystem not available"));
		return FMassEntityHandle();
	}

	FMassEntityManager& EM = MassSub->GetMutableEntityManager();

	// Build archetype from the profile's fragment types.
	TArray<const UScriptStruct*> FragmentTypes;
	FragmentTypes.Reserve(Profile.Fragments.Num());
	for (const FMassNetFragmentFieldDesc& FragDesc : Profile.Fragments)
	{
		if (FragDesc.FragmentType)
		{
			FragmentTypes.Add(FragDesc.FragmentType);
		}
	}

	if (FragmentTypes.IsEmpty())
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ClientSubsystem] SpawnClientEntity: No fragment types in profile SchemaId=0x%08X")
			, Profile.SchemaId);
		return FMassEntityHandle();
	}

	for (const UScriptStruct* FragType : FragmentTypes)
	{
		UE_LOG(LogMassIrisReplication, Verbose
			, TEXT("[ClientSubsystem] SpawnClientEntity: Archetype fragment type: %s")
			, *FragType->GetName());
	}

	// Profile-based fallback archetype: replicated fragment types ONLY, no tags. In particular it
	// carries no FMassNetClientActorReplicatedTag, so tag-gated client processors (movement/
	// interpolation) will NOT run on these entities - fragment state is still applied directly by
	// ApplyProxyStateToEntity, but the tag-driven client behavior is absent. This is an intentional,
	// documented limitation: the fallback delivers fragment data only. Full client behavior requires
	// the template-based spawn path to succeed (which carries the tags).
	FMassArchetypeHandle Archetype = EM.CreateArchetype(FragmentTypes);
	if (!Archetype.IsValid())
	{
		UE_LOG(LogMassIrisReplication, Error
			, TEXT("[ClientSubsystem] SpawnClientEntity: CreateArchetype returned INVALID handle for SchemaId=0x%08X")
			, Profile.SchemaId);
		return FMassEntityHandle();
	}

	FMassEntityHandle Entity = EM.CreateEntity(Archetype);

	UE_LOG(LogMassIrisReplication, Verbose
		, TEXT("[ClientSubsystem] SpawnClientEntity: Entity Index=%d Serial=%d SchemaId=0x%08X")
		, Entity.Index, Entity.SerialNumber, Profile.SchemaId);

	return Entity;
}

void UMassNetClientSubsystem::DestroyClientEntity(FMassEntityHandle Entity)
{
	if (!Entity.IsValid())
	{
		return;
	}

	UMassEntitySubsystem* MassSub = GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (!MassSub)
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ClientSubsystem] DestroyClientEntity: UMassEntitySubsystem not available"));
		return;
	}

	FMassEntityManager& EM = MassSub->GetMutableEntityManager();

	if (EM.IsEntityValid(Entity))
	{
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[ClientSubsystem] DestroyClientEntity: Destroying entity Index=%d Serial=%d")
			, Entity.Index, Entity.SerialNumber);
		EM.DestroyEntity(Entity);
	}
	else
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ClientSubsystem] DestroyClientEntity: Entity Index=%d Serial=%d is not valid (already destroyed?)")
			, Entity.Index, Entity.SerialNumber);
	}
}

bool UMassNetClientSubsystem::ApplyProxyStateToEntity(
	const UMassNetGenericProxy& Proxy, FMassEntityHandle Entity)
{
	if (!Proxy.Profile.IsValid() || !Entity.IsValid())
	{
		return false;
	}

	UMassEntitySubsystem* MassSub = GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (!MassSub)
	{
		return false;
	}

	FMassEntityManager& EM = MassSub->GetMutableEntityManager();
	if (!EM.IsEntityValid(Entity))
	{
		return false;
	}

	const FMassNetReplicationProfile& Profile = *Proxy.Profile;
	const FMassEntityView EntityView(EM, Entity);

	// On clients, Iris populates ReplicatedStateBuffer via push-based replication.
	// Read from it instead of the server-only StateBuffer.
	const TArray<uint8>& SourceBuffer = Proxy.ReplicatedStateBuffer;
	if (SourceBuffer.Num() == 0)
	{
		// No replicated data received yet -- nothing to apply.
		return false;
	}

	// Reject upfront on a whole-buffer size mismatch. Applying earlier fragments before a
	// per-field guard bails would leave the entity in a torn, partially-updated state. Abort
	// cleanly with no partial apply instead.
	if (SourceBuffer.Num() != static_cast<int32>(Profile.SlotSize))
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[ClientSubsystem] ApplyProxyStateToEntity: Buffer size mismatch (buffer %d != SlotSize %u). "
				 "Aborting with no partial apply.")
			, SourceBuffer.Num(), Profile.SlotSize);
		return false;
	}

	uint32 BufferOffset = 0;
	int32 FieldsCopied = 0;
	for (const FMassNetFragmentFieldDesc& FragDesc : Profile.Fragments)
	{
		FStructView FragView = EntityView.GetFragmentDataStruct(FragDesc.FragmentType);
		uint8* FragmentData = FragView.GetMemory();
		if (!FragmentData)
		{
			// Fragment not present on this entity -- skip its portion of the buffer. Bounds-check
			// the skip the same way the present-fragment paths guard their copies: a bump past the
			// buffer end means the wire layout disagrees with the profile, so abort.
			if (BufferOffset + FragDesc.TotalFieldSize > static_cast<uint32>(SourceBuffer.Num()))
			{
				UE_LOG(LogMassIrisReplication, Warning
					, TEXT("[ClientSubsystem] ApplyProxyStateToEntity: Absent-fragment skip overrun at offset %u (slot %u, buffer %d). Aborting.")
					, BufferOffset, FragDesc.TotalFieldSize, SourceBuffer.Num());
				return false;
			}
			BufferOffset += FragDesc.TotalFieldSize;
			continue;
		}

		if (FragDesc.Serializer)
		{
			if (BufferOffset + FragDesc.TotalFieldSize > static_cast<uint32>(SourceBuffer.Num()))
			{
				UE_LOG(LogMassIrisReplication, Warning
					, TEXT("[ClientSubsystem] ApplyProxyStateToEntity: Custom-serializer buffer overrun at offset %u (slot %u, buffer %d). Aborting.")
					, BufferOffset, FragDesc.TotalFieldSize, SourceBuffer.Num());
				return false;
			}
			FragDesc.Serializer->Unpack(SourceBuffer.GetData() + BufferOffset, FragmentData);
			BufferOffset += FragDesc.TotalFieldSize;
			++FieldsCopied;
		}
		else
		{
			for (const FProperty* Prop : FragDesc.Properties)
			{
				if (BufferOffset + Prop->GetSize() > static_cast<uint32>(SourceBuffer.Num()))
				{
					UE_LOG(LogMassIrisReplication, Warning
						, TEXT("[ClientSubsystem] ApplyProxyStateToEntity: Buffer overrun at offset %u (buffer size %d). Aborting.")
						, BufferOffset, SourceBuffer.Num());
					return false;
				}
				void* PropDst = Prop->ContainerPtrToValuePtr<void>(FragmentData);
				const void* PropSrc = SourceBuffer.GetData() + BufferOffset;
				FMemory::Memcpy(PropDst, PropSrc, Prop->GetSize());
				BufferOffset += Prop->GetSize();
				++FieldsCopied;
			}
		}
	}

	return true;
}

void UMassNetClientSubsystem::RegisterClientProxy(UMassNetGenericProxy* Proxy)
{
	if (Proxy && !ClientProxies.Contains(Proxy))
	{
		ClientProxies.Add(Proxy);
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[ClientSubsystem] RegisterClientProxy: Proxy=%s, TotalClientProxies=%d")
			, *GetNameSafe(Proxy), ClientProxies.Num());
	}
}

void UMassNetClientSubsystem::UnregisterClientProxy(UMassNetGenericProxy* Proxy)
{
	const int32 Removed = ClientProxies.RemoveSingle(Proxy);
	if (Removed > 0)
	{
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[ClientSubsystem] UnregisterClientProxy: Proxy=%s, TotalClientProxies=%d")
			, *GetNameSafe(Proxy), ClientProxies.Num());
	}
}

void UMassNetClientSubsystem::TickClientProxies()
{
	// Flat-array scan, no LOD or distance gate. Cost is O(N) cold-cache pointer chasing per
	// frame. Acceptable for current sub-thousand scenarios. A spatial-cell variant would
	// amortise this to O(N/K); making this LOD-aware here in isolation would just move the
	// cost.
	if (ClientProxies.IsEmpty())
	{
		return;
	}

	int32 Applied = 0;

	for (UMassNetGenericProxy* Proxy : ClientProxies)
	{
		if (Proxy && Proxy->ClientEntityHandle.IsValid() && Proxy->Profile.IsValid()
			&& Proxy->bReplicatedStateDirty)
		{
			// Only apply when Iris delivered new data (OnRep set the flag).
			// Between updates, skip to let the client interpolation processor advance
			// the position smoothly using velocity-based dead reckoning.
			// Clear the dirty flag only on a successful apply so a failed apply (size mismatch,
			// buffer overrun, transient invalid entity) retries next frame instead of waiting
			// for the next OnRep.
			if (ApplyProxyStateToEntity(*Proxy, Proxy->ClientEntityHandle))
			{
				Proxy->bReplicatedStateDirty = false;
				++Applied;
			}
		}
	}
}
