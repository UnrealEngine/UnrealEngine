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

	// FWorldDelegates::OnWorldPreActorTick is shared with the whole engine, so subscribe for this
	// subsystem's lifetime. The handler early-outs on an empty retry queue.
	WorldPreActorTickHandle = FWorldDelegates::OnWorldPreActorTick.AddUObject(
		this, &UMassNetClientSubsystem::OnWorldPreActorTick);
}

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
void UMassNetClientSubsystem::OnReloadComplete(EReloadCompleteReason /*Reason*/)
{
	UE_LOGF(LogMassIrisReplication, Warning
		, "[ClientSubsystem] OnReloadComplete: flushing %d profile(s). Existing proxies still "
			 "hold the stale layout; a client restart is required for full correctness."
		, ProfileRegistry.Num());
	ProfileRegistry.Empty();

	// A reload can supply the missing type or change the layout, so let later refusals report again.
	ReportedRefusalCauses.Empty();
	ReportedObjectRefMismatches.Empty();
	ReportedObjectRefClassMismatches.Empty();
}
#endif

void UMassNetClientSubsystem::Deinitialize()
{
	bDeinitialized = true;
	FWorldDelegates::OnWorldPreActorTick.Remove(WorldPreActorTickHandle);
	WorldPreActorTickHandle.Reset();
	PendingClientProxies.Empty();
	PendingProxiesScratch.Empty();
	PendingTemplateWaits.Empty();

	UE_LOGF(LogMassIrisReplication, Log
		, "[ClientSubsystem] Deinitialize: ClientProxies=%d, Profiles=%d, NetIDBindings=%d"
		, ClientProxies.Num(), ProfileRegistry.Num(), NetIDToEntity.Num());

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadCompleteHandle);
#endif

	// Broadcast per-NetID unbinds before dropping the map and before UnregisterProvider so
	// consumers caching NetID->Entity (UMassAgentSubsystem via UMassNetworkSubsystem's
	// OnEntityUnbound delegate, plus any future provider-aware listener) see the lifecycle
	// ending.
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

	// Copied before iterating. DestroyClientEntity leaves ClientProxies alone today (client entities
	// carry no FMassNetReplicationFragment, so UMassNetDeregistrationObserver never fires), but putting
	// the rep fragment on client entities would make the destroy re-enter this list.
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
	ReportedRefusalCauses.Empty();
	ReportedObjectRefMismatches.Empty();
	ReportedObjectRefClassMismatches.Empty();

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
	UE_LOGF(LogMassIrisReplication, Log
		, "[ClientSubsystem] BindEntityToNetID: NetID=%u Entity=[%d:%d]"
		, NetID.GetValue(), Entity.Index, Entity.SerialNumber);
}

void UMassNetClientSubsystem::UnbindNetID(FMassNetworkID NetID, FMassEntityHandle ExpectedEntity)
{
	if (!NetID.IsValid())
	{
		return;
	}

	// Staleness gate, see this function's declaration for why. A default-constructed ExpectedEntity
	// disables it (force-remove path, currently unused).
	const FMassEntityHandle* Found = NetIDToEntity.Find(NetID);
	if (!Found)
	{
		return;
	}
	if (ExpectedEntity.IsSet() && *Found != ExpectedEntity)
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[ClientSubsystem] UnbindNetID: NetID=%u - stored Entity=[%d:%d] != Expected=[%d:%d]; "
				 "skipping (stale detach against re-bound entity)"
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
		UE_LOGF(LogMassIrisReplication, Log
			, "[ClientSubsystem] UnbindNetID: NetID=%u Entity=[%d:%d]"
			, NetID.GetValue(), Removed.Index, Removed.SerialNumber);
	}
}

// - Client Entity Management -

bool UMassNetClientSubsystem::ShouldReportRefusal(FMassNetSchemaId SchemaId, EMassNetClientRefusal Cause) const
{
	const uint8* Causes = ReportedRefusalCauses.Find(SchemaId);
	return Causes == nullptr || (*Causes & (1u << static_cast<uint8>(Cause))) == 0;
}

TSharedPtr<const FMassNetReplicationProfile> UMassNetClientSubsystem::RefuseProfile(
	FMassNetSchemaId SchemaId, EMassNetClientRefusal Cause)
{
	const uint8 Bit = static_cast<uint8>(1u << static_cast<uint8>(Cause));
	if (uint8* Causes = ReportedRefusalCauses.Find(SchemaId))
	{
		*Causes |= Bit;
	}
	else if (ReportedRefusalCauses.Num() < MaxReportedRefusals)
	{
		ReportedRefusalCauses.Add(SchemaId, Bit);
	}
	return nullptr;
}

TSharedPtr<const FMassNetReplicationProfile> UMassNetClientSubsystem::BuildClientProfile(
	FMassNetSchemaId SchemaId, const TArray<FString>& FragmentTypePaths
	, const TArray<FString>& ExtraScopePaths)
{
	if (TSharedPtr<const FMassNetReplicationProfile> Existing = GetProfile(SchemaId))
	{
		return Existing;
	}

	if (FragmentTypePaths.IsEmpty())
	{
		UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::NoPaths), LogMassIrisReplication, Warning
			, "[ClientSubsystem] BuildClientProfile: No fragment type paths for SchemaId=0x%08X"
			, SchemaId);

		return RefuseProfile(SchemaId, EMassNetClientRefusal::NoPaths);
	}

	// Resolve every path before scanning any of them: a marker-scoped rule is a predicate over the whole
	// fragment set, so the set must be complete before the first classification decision.
	TArray<const UScriptStruct*> FragmentTypes;
	FragmentTypes.Reserve(FragmentTypePaths.Num());

	for (const FString& Path : FragmentTypePaths)
	{
		UScriptStruct* FragmentType = FindObject<UScriptStruct>(nullptr, *Path);
		if (!FragmentType)
		{
#if UE_BUILD_SHIPPING
			// Shipping clients must not perform a server-path-driven synchronous LoadObject: a hostile
			// or compromised server could otherwise force arbitrary package loads on the GT net-receive
			// path. A miss here is either a type whose module has not loaded yet or a bad header, and
			// without the load there is no way to tell them apart, so leave FragmentType null for the
			// rejection below.
			UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::UnresolvedTypes), LogMassIrisReplication, Warning
				, "[ClientSubsystem] BuildClientProfile: Fragment type '%ls' not resident; LoadObject "
					 "fallback is disabled on shipping clients - rejecting profile for SchemaId=0x%08X."
				, *Path, SchemaId);
#else
			// Non-shipping only, for content iteration: LoadObject here is a synchronous disk load on the
			// GT net-receive path and stalls the frame when the package is not resident, so log it loudly
			// to keep the hitch attributable. Ungated, since the load may succeed and this is not a refusal
			// diagnostic.
			UE_LOGF(LogMassIrisReplication, Warning
				, "[ClientSubsystem] BuildClientProfile: Fragment type '%ls' not resident; falling back to "
					 "synchronous LoadObject on the net-receive path (may stall the frame)."
				, *Path);
			FragmentType = LoadObject<UScriptStruct>(nullptr, *Path);
#endif
		}
		if (!FragmentType)
		{
			UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::UnresolvedTypes), LogMassIrisReplication, Warning
				, "[ClientSubsystem] BuildClientProfile: Failed to resolve fragment type '%ls'"
				, *Path);
			continue;
		}

		// Defense-in-depth: fragment type paths arrive over the wire. A well-behaved server only ever
		// sends FMassFragment-derived types (its profile is built from FMassFragmentBitSet), so a
		// non-fragment here means a corrupt or hostile header. Rejecting the whole profile keeps an
		// arbitrary UScriptStruct, possibly one just loaded synchronously, out of CreateArchetype.
		//
		// Returns rather than continuing: nothing in a corrupt header is salvageable, and a profile
		// missing any fragment could never match the server's SchemaId. (The resolve-failure path above
		// continues so it can log every unresolved type before the count-equality reject below.)
		if (!FragmentType->IsChildOf(FMassFragment::StaticStruct()))
		{
			UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::NonFragmentType), LogMassIrisReplication, Warning
				, "[ClientSubsystem] BuildClientProfile: resolved type '%ls' is not a FMassFragment - "
					 "rejecting profile for SchemaId=0x%08X."
				, *Path, SchemaId);

			return RefuseProfile(SchemaId, EMassNetClientRefusal::NonFragmentType);
		}

		FragmentTypes.Add(FragmentType);
	}

	// Count equality is the test because the loop above appends one entry per resolved path, and a path
	// resolving to a non-fragment has already returned. A single unresolved path is fatal: the fragment is
	// missing from the profile, so this end can never hash the server's SchemaId. Caught here rather than
	// by the mismatch below, because the snapshot call underneath closes the exclusion registration window
	// process-wide and would do so on behalf of a header that cannot produce a usable profile.
	if (FragmentTypes.Num() != FragmentTypePaths.Num())
	{
		UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::UnresolvedTypes), LogMassIrisReplication, Warning
			, "[ClientSubsystem] BuildClientProfile: Only %d of %d fragment type(s) resolved for "
				 "SchemaId=0x%08X - see the preceding 'Failed to resolve fragment type' warning(s)."
			, FragmentTypes.Num(), FragmentTypePaths.Num(), SchemaId);
		return RefuseProfile(SchemaId, EMassNetClientRefusal::UnresolvedTypes);
	}

	// This call caches the process-wide snapshot and closes the exclusion registration window, so it gets a
	// line of its own to keep that visible. On the client the trigger is the first creation header whose
	// paths all resolve, which makes the latch time traffic-driven: a module registering after it loses its
	// rules on this end only. See the LIFECYCLE block on FMassNetReplicationExclusionRegistry.
	const FMassNetReplicationExclusions& ProjectExclusions =
		FMassNetReplicationExclusions::GetProjectDefaultUnresolved();

	// The server resolves against its raw archetype composition and ships any marker that armed but carries
	// no payload, so the marker sets match on both ends (see MARKERS on FMassNetReplicationExclusionRegistry).
	// What still diverges into the SchemaId reject below is the two ends registering different rule sets. No
	// whole-fragment skip is needed, since the server already filtered FragmentTypePaths.
	// Wire fragments plus the sender's armed payload-less markers. Matched by path, so a marker whose type
	// is not resident still arms its rules here exactly as it did on the sender.
	TArray<FName> ScopePaths;
	ScopePaths.Reserve(FragmentTypes.Num() + ExtraScopePaths.Num());
	TStringBuilder<256> PathBuilder;
	for (const UScriptStruct* FragmentType : FragmentTypes)
	{
		PathBuilder.Reset();
		FragmentType->GetPathName(nullptr, PathBuilder);
		ScopePaths.Add(FName(PathBuilder.ToView()));
	}
	for (const FString& Path : ExtraScopePaths)
	{
		ScopePaths.AddUnique(FName(*Path));
	}

	const FMassNetResolvedExclusions Resolved = ProjectExclusions.ResolveForFragmentPaths(ScopePaths);

	TArray<FMassNetFragmentFieldDesc> ReplicatedFragments;
	ReplicatedFragments.Reserve(FragmentTypes.Num());

	for (const UScriptStruct* FragmentType : FragmentTypes)
	{
		// Scan fragment payload the same way the server does (POD UPROPERTYs minus CPF_RepSkip,
		// matching UE's FRepLayout convention for struct members; or a custom serializer).
		FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*FragmentType, Resolved);
		if (Desc.HasPayload())
		{
			// Share the per-fragment audit-log format with the server build path so client-
			// and server-side diagnostics carry the same (name, CPP type, size) triple.
			FMassNetProfileBuilder::LogReplicatedFragmentSummary(TEXT("ClientSubsystem.BuildClientProfile"), FragmentType, Desc);
			ReplicatedFragments.Add(MoveTemp(Desc));
		}
	}

	if (ReplicatedFragments.IsEmpty())
	{
		UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::NoPayload), LogMassIrisReplication, Warning
			, "[ClientSubsystem] BuildClientProfile: No replicated fragments resolved for SchemaId=0x%08X"
			, SchemaId);
		return RefuseProfile(SchemaId, EMassNetClientRefusal::NoPayload);
	}

	TSharedPtr<FMassNetReplicationProfile> Profile = MakeShared<FMassNetReplicationProfile>();
	Profile->Fragments = MoveTemp(ReplicatedFragments);
	Profile->SchemaId = FMassNetProfileBuilder::ComputeSchemaId(Profile->Fragments);

	// Hard reject on SchemaId mismatch. Every path resolved to get here, so the two ends classified the
	// same fragment set differently: incompatible layouts, or exclusion rule sets that differ. Applying
	// the bytes would silently corrupt state.
	if (Profile->SchemaId != SchemaId)
	{
		UE_CLOGF(ShouldReportRefusal(SchemaId, EMassNetClientRefusal::SchemaMismatch), LogMassIrisReplication, Error
			, "[ClientSubsystem] BuildClientProfile: SchemaId mismatch - server=0x%08X client=0x%08X. "
				 "Refusing to build profile; client and server have incompatible fragment layouts or "
				 "differing exclusion rules."
			, SchemaId, Profile->SchemaId);

		// This compares the header's own path list against the SchemaId it claims, so it is a verdict on
		// the header. A later header for the same archetype may carry a different list, and gets its own
		// build attempt (the Error above reports once per SchemaId).
		return RefuseProfile(SchemaId, EMassNetClientRefusal::SchemaMismatch);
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

	UE_LOGF(LogMassIrisReplication, Log
		, "[ClientSubsystem] BuildClientProfile: Built client profile SchemaId=0x%08X, %d fragments, SlotSize=%u"
		, Profile->SchemaId, Profile->Fragments.Num(), Profile->SlotSize);

	return Profile;
}

FMassEntityHandle UMassNetClientSubsystem::SpawnClientEntity(const FMassNetReplicationProfile& Profile)
{
	UWorld* World = GetWorld();
	UMassEntitySubsystem* MassSub = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (!MassSub)
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "[ClientSubsystem] SpawnClientEntity: UMassEntitySubsystem not available");
		return FMassEntityHandle();
	}

	FMassEntityManager& EM = MassSub->GetMutableEntityManager();

	TArray<const UScriptStruct*> FragmentTypes;
	FragmentTypes.Reserve(Profile.Fragments.Num());
	for (const FMassNetFragmentFieldDesc& FragDesc : Profile.Fragments)
	{
		FragmentTypes.Add(FragDesc.FragmentType);
	}

	if (FragmentTypes.IsEmpty())
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ClientSubsystem] SpawnClientEntity: No fragment types in profile SchemaId=0x%08X"
			, Profile.SchemaId);
		return FMassEntityHandle();
	}

	for (const UScriptStruct* FragType : FragmentTypes)
	{
		UE_LOGF(LogMassIrisReplication, Verbose
			, "[ClientSubsystem] SpawnClientEntity: Archetype fragment type: %ls"
			, *FragType->GetName());
	}

	// Profile-based fallback archetype: replicated fragment types ONLY, no tags. In particular it
	// carries no FMassNetClientActorReplicatedTag, so tag-gated client processors (movement/
	// interpolation) will NOT run on these entities - ApplyProxyStateToEntity still applies fragment
	// state, but the tag-driven client behavior is absent. Full client behavior requires the
	// template-based spawn path to succeed (which carries the tags).
	FMassArchetypeHandle Archetype = EM.CreateArchetype(FragmentTypes);
	if (!Archetype.IsValid())
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "[ClientSubsystem] SpawnClientEntity: CreateArchetype returned INVALID handle for SchemaId=0x%08X"
			, Profile.SchemaId);
		return FMassEntityHandle();
	}

	FMassEntityHandle Entity = EM.CreateEntity(Archetype);

	UE_LOGF(LogMassIrisReplication, Verbose
		, "[ClientSubsystem] SpawnClientEntity: Entity Index=%d Serial=%d SchemaId=0x%08X"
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
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ClientSubsystem] DestroyClientEntity: UMassEntitySubsystem not available");
		return;
	}

	FMassEntityManager& EM = MassSub->GetMutableEntityManager();

	if (EM.IsEntityValid(Entity))
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[ClientSubsystem] DestroyClientEntity: Destroying entity Index=%d Serial=%d"
			, Entity.Index, Entity.SerialNumber);
		EM.DestroyEntity(Entity);
	}
	else
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ClientSubsystem] DestroyClientEntity: Entity Index=%d Serial=%d is not valid (already destroyed?)"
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
		return false;
	}

	// Reject upfront on a whole-buffer size mismatch. Applying earlier fragments before a
	// per-field guard bails would leave the entity in a torn, partially-updated state. Abort
	// cleanly with no partial apply instead.
	if (SourceBuffer.Num() != static_cast<int32>(Profile.SlotSize))
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ClientSubsystem] ApplyProxyStateToEntity: Buffer size mismatch (buffer %d != SlotSize %u). "
				 "Aborting with no partial apply."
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
				UE_LOGF(LogMassIrisReplication, Warning
					, "[ClientSubsystem] ApplyProxyStateToEntity: Absent-fragment skip overrun at offset %u (slot %u, buffer %d). Aborting."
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
				UE_LOGF(LogMassIrisReplication, Warning
					, "[ClientSubsystem] ApplyProxyStateToEntity: Custom-serializer buffer overrun at offset %u (slot %u, buffer %d). Aborting."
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
					UE_LOGF(LogMassIrisReplication, Warning
						, "[ClientSubsystem] ApplyProxyStateToEntity: Buffer overrun at offset %u (buffer size %d). Aborting."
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

bool UMassNetClientSubsystem::ApplyProxyObjectRefsToEntity(
	const UMassNetGenericProxy* Proxy, const FMassEntityHandle Entity)
{
	if (Proxy == nullptr || !Proxy->Profile.IsValid() || !Entity.IsValid())
	{
		return false;
	}

	const FMassNetReplicationProfile& Profile = *Proxy->Profile;
	if (Proxy->ReplicatedObjectRefs.Num() != Profile.NumObjectRefs)
	{
		bool bAlreadyReported = false;
		ReportedObjectRefMismatches.Add(Profile.SchemaId, &bAlreadyReported);
		UE_CLOGF(!bAlreadyReported, LogMassIrisReplication, Warning
			, "[ClientSubsystem] Object reference array has %d entries, profile expects %d. SchemaId=0x%08X. "
				 "References will not apply until they match."
			, Proxy->ReplicatedObjectRefs.Num(), Profile.NumObjectRefs, Profile.SchemaId);
		return false;
	}

	UMassEntitySubsystem* MassEntitySubsystem = GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (!MassEntitySubsystem)
	{
		return false;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();
	if (!EntityManager.IsEntityValid(Entity))
	{
		return false;
	}

	const FMassEntityView EntityView(EntityManager, Entity);
	int32 ObjectRefSlot = 0;
	for (const FMassNetFragmentFieldDesc& FragDesc : Profile.Fragments)
	{
		uint8* FragmentData = FragDesc.ObjectRefFields.IsEmpty()
			? nullptr
			: EntityView.GetFragmentDataStruct(FragDesc.FragmentType).GetMemory();
		for (const FMassNetObjectRefField& RefField : FragDesc.ObjectRefFields)
		{
			const UObject* Object = Proxy->ReplicatedObjectRefs[ObjectRefSlot++].Get();
			if (Object != nullptr && !Object->IsA(RefField.Property->PropertyClass))
			{
				bool bAlreadyReported = false;
				ReportedObjectRefClassMismatches.Add(Profile.SchemaId, &bAlreadyReported);
				UE_CLOGF(!bAlreadyReported, LogMassIrisReplication, Warning
					, "[ClientSubsystem] Object reference '%ls' resolved to %ls, field expects %ls. SchemaId=0x%08X. Writing null."
					, *RefField.MemberPath, *Object->GetClass()->GetName(), *RefField.Property->PropertyClass->GetName(), Profile.SchemaId);
				Object = nullptr;
			}
			if (FragmentData != nullptr)
			{
				RefField.Property->SetObjectPropertyValue(FragmentData + RefField.OffsetInFragment, const_cast<UObject*>(Object));
			}
		}
	}

	return true;
}

void UMassNetClientSubsystem::TickClientProxies()
{
	// Flat-array scan, no LOD or distance gate. Cost is O(N) cold-cache pointer chasing per frame,
	// acceptable for current sub-thousand scenarios. A spatial-cell variant would amortise it to O(N/K).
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
			// OnRep sets the dirty flag, so between updates this skips and lets the client interpolation
			// processor dead-reckon the position from velocity. Cleared only on a successful apply, so a
			// failed one (size mismatch, buffer overrun, transient invalid entity) retries next frame
			// instead of waiting for the next OnRep.
			if (ApplyProxyStateToEntity(*Proxy, Proxy->ClientEntityHandle))
			{
				Proxy->bReplicatedStateDirty = false;
				++Applied;
			}
		}

		const bool bHasPendingObjectRefs = Proxy && Proxy->ClientEntityHandle.IsValid() && Proxy->Profile.IsValid()
			&& Proxy->bReplicatedObjectRefsDirty;
		if (bHasPendingObjectRefs)
		{
			if (ApplyProxyObjectRefsToEntity(Proxy, Proxy->ClientEntityHandle))
			{
				Proxy->bReplicatedObjectRefsDirty = false;
				OnClientProxyObjectRefsApplied.Broadcast(Proxy);
			}
		}
	}
}
