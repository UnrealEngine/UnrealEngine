// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetProcessors.h"
#include "MassNetFragments.h"
#include "MassNetProxy.h"
#include "MassNetProfile.h"
#include "MassNetProfileBuilder.h"
#include "MassNetFragmentSerializer.h"
#include "MassNetServerSubsystem.h"
#include "MassNetClientSubsystem.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/EntityFragments.h"
#include "Mass/ExecutionContext.h"
#include "Engine/World.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationBridgeTypes.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/Prioritization/NetObjectPrioritizer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetProcessors)

namespace UE::Mass::Net::Private
{
	// Stable key for the proxy creation header's TemplateId field.
	// Not a real asset path - just a unique key for the template ID registry.
	static const FSoftObjectPath DefaultTemplatePath(TEXT("/MassIrisReplication/DefaultTemplate"));
}

//----------------------------------------------------------------------//
//  UMassNetRegistrationProcessor
//----------------------------------------------------------------------//
UMassNetRegistrationProcessor::UMassNetRegistrationProcessor()
	: RegistrationQuery(*this)
{
	// GT-only because the body talks to UObjectReplicationBridge::StartReplicatingRootObject
	// and UReplicationSystem::SetStaticPriority/SetPrioritizer - those are GT-only by Iris
	// contract.
	bRequiresGameThreadExecution = true;
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Server);

	// No ExecuteBefore(SyncProcessor): Execute hints only order processors WITHIN a phase.
	// Reg runs in PrePhysics and Sync in PostPhysics, so the phase ordering alone guarantees
	// Reg-before-Sync. A cross-phase hint is a no-op that would mislead if a phase is moved.
}

void UMassNetRegistrationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	RegistrationQuery.AddRequirement<FMassNetReplicationFragment>(EMassFragmentAccess::ReadWrite);
	RegistrationQuery.AddTagRequirement<FMassNetReplicatedTag>(EMassFragmentPresence::All);
	// FMassNetSchemaFragment is optional - entities can be replicated without explicit config
	// (the registration processor will use defaults).
	RegistrationQuery.RegisterWithProcessor(*this);

	UE_LOGF(LogMassIrisReplication, Log, "[RegProc] ConfigureQueries: query configured "
		"(FMassNetReplicationFragment RW + FMassNetReplicatedTag + FMassNetSchemaFragment)");
}

void UMassNetRegistrationProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	UWorld* World = Owner.GetWorld();
	NetSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(World);
}

void UMassNetRegistrationProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (!NetSubsystem)
	{
		// Per-instance counter - function-local statics fold all processor instances (and all
		// PIE worlds) into a single cadence, which is misleading. Member counter makes the
		// "once per 300 frames" claim accurate per-processor-instance.
		if ((NullSubsystemLogCounter++ % 300) == 0)
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[RegProc] Execute: NetSubsystem is NULL - skipping. (logged every 300 frames)");
		}
		return;
	}

	UObjectReplicationBridge* Bridge = NetSubsystem->GetBridge();

	int32 TotalEntitiesProcessed = 0;
	int32 TotalProfilesBuilt = 0;
	int32 TotalProxiesAllocated = 0;
	int32 TotalIrisRegistered = 0;
	int32 TotalIrisFailed = 0;

	RegistrationQuery.ForEachEntityChunk(Context
		, [this, &EntityManager, Bridge, &TotalEntitiesProcessed, &TotalProfilesBuilt
		 , &TotalProxiesAllocated, &TotalIrisRegistered, &TotalIrisFailed](FMassExecutionContext& Context)
		{
			TArrayView<FMassNetReplicationFragment> RepFragments = Context.GetMutableFragmentView<FMassNetReplicationFragment>();
			const int32 NumEntities = Context.GetNumEntities();
			TotalEntitiesProcessed += NumEntities;

			FMassNetSchemaId ChunkSchemaId = InvalidMassNetSchemaId;
			TSharedPtr<const FMassNetReplicationProfile> ChunkProfile;

			for (int32 i = 0; i < NumEntities; ++i)
			{
				FMassNetReplicationFragment& RepFragment = RepFragments[i];

				if (RepFragment.SchemaId == InvalidMassNetSchemaId)
				{
					if (ChunkSchemaId == InvalidMassNetSchemaId)
					{
						FMassEntityHandle Entity = Context.GetEntity(i);
						FMassArchetypeHandle Archetype = EntityManager.GetArchetypeForEntityUnsafe(Entity);
						FMassArchetypeCompositionDescriptor Composition = EntityManager.GetArchetypeComposition(Archetype);

						// Passed explicitly rather than defaulted: this call is what caches the project
						// snapshot and closes the exclusion registration window for the process, so it
						// should be visible here rather than hidden in a default argument.
						TSharedPtr<FMassNetReplicationProfile> NewProfile =
							FMassNetProfileBuilder::BuildFromComposition(Composition
								, FMassNetReplicationExclusions::GetProjectDefaultUnresolved());
						if (!NewProfile.IsValid() || NewProfile->IsEmpty())
						{
							// BuildFromComposition returns null for any of several reasons (enumerated on
							// its declaration) and logs the specific cause itself, so defer to the
							// preceding [ProfileBuilder] line rather than naming a cause here.
							UE_LOGF(LogMassIrisReplication, Warning
								, "[RegProc] No usable replication profile for archetype (see preceding "
									 "[ProfileBuilder] log for the reason). Skipping the remaining %d of %d "
									 "entities in this chunk."
								, NumEntities - i, NumEntities);
							return;
						}

						ChunkProfile = NetSubsystem->GetProfile(NewProfile->SchemaId);
						if (!ChunkProfile.IsValid())
						{
							NetSubsystem->RegisterProfile(NewProfile);
							ChunkProfile = NewProfile;
							++TotalProfilesBuilt;
						}
						ChunkSchemaId = ChunkProfile->SchemaId;
					}

					RepFragment.SchemaId = ChunkSchemaId;
				}
				else if (!ChunkProfile.IsValid())
				{
					if (TSharedPtr<const FMassNetReplicationProfile> Resolved = NetSubsystem->GetProfile(RepFragment.SchemaId))
					{
						ChunkSchemaId = RepFragment.SchemaId;
						ChunkProfile = Resolved;
					}
					else
					{
						// RepFragment.SchemaId is set but the registry has no matching profile (proxy
						// freed and re-issued, or a registry flush). Clear it so this entity rebuilds
						// from its archetype on a later tick instead of staying tagged-as-replicated
						// forever with no proxy. Critically, do NOT cache this dead id as ChunkSchemaId:
						// leaving the chunk cache invalid lets a fresh (InvalidMassNetSchemaId) entity
						// later in this same chunk trigger a real rebuild rather than inheriting the
						// dead id via the stamp in the branch above.
						UE_LOGF(LogMassIrisReplication, Warning
							, "[RegProc] Execute: SchemaId=0x%08X on entity %ls has no matching profile "
								 "in the registry; clearing it to force a rebuild on a later tick."
							, RepFragment.SchemaId, *Context.GetEntity(i).DebugGetDescription());
						RepFragment.SchemaId = InvalidMassNetSchemaId;
					}
				}
				else if (ChunkSchemaId != InvalidMassNetSchemaId)
				{
					// We cache ChunkSchemaId/ChunkProfile off the first entity and reuse them for the
					// whole chunk - correct today because a chunk is one archetype, so every entity
					// resolves to the same schema. Enforce that assumption so a future shared-fragment
					// variation can't silently mis-tag the rest of the chunk.
					checkSlow(RepFragment.SchemaId == ChunkSchemaId);
				}

				// The ChunkProfile dependency here only gates NEW allocations. An already-allocated
				// proxy holds its own Profile via the shared_ptr it was handed, so emptying ProfileRegistry
				// (e.g. OnReloadComplete) does NOT invalidate it - the sync path keeps working and Iris
				// registration below proceeds off the Proxy, not ChunkProfile. The registry only matters
				// for new entities that need to share the schema; OnReloadComplete already documents that a
				// restart is required for full correctness.
				if (RepFragment.ProxyPoolIndex == INDEX_NONE && RepFragment.SchemaId != InvalidMassNetSchemaId && ChunkProfile.IsValid())
				{
					const uint32 TemplateId = NetSubsystem->RegisterTemplate(
						UE::Mass::Net::Private::DefaultTemplatePath);

					RepFragment.ProxyPoolIndex = NetSubsystem->AllocateProxy(ChunkProfile, TemplateId);
					++TotalProxiesAllocated;

					UMassNetGenericProxy* Proxy = NetSubsystem->GetProxy(RepFragment.ProxyPoolIndex);
					if (Proxy)
					{
						const FMassEntityHandle Entity = Context.GetEntity(i);
						Proxy->EntityHandle = Entity;

						// Read the template GUID and replication config from the const shared fragment
						// (set by the replication trait during BuildTemplate). The GUID is serialized in
						// the creation header for client-side template-based entity spawning;
						// ReplicationConfig drives per-entity Iris cull distance and prioritizer choice.
						const FMassNetSchemaFragment* SchemaFrag = EntityManager.GetConstSharedFragmentDataPtr<FMassNetSchemaFragment>(Entity);
						if (SchemaFrag)
						{
							if (SchemaFrag->TemplateConfigGuid.IsValid())
							{
								Proxy->TemplateConfigGuid = SchemaFrag->TemplateConfigGuid;
								Proxy->TemplateFlavorHash = SchemaFrag->TemplateFlavorHash;
								UE_LOGF(LogMassIrisReplication, Verbose
									, "[RegProc] Set template GUID on proxy: %ls FlavorHash=%u"
									, *Proxy->TemplateConfigGuid.ToString(), Proxy->TemplateFlavorHash);
							}
							Proxy->ReplicationConfig = SchemaFrag->ReplicationConfig;
							UE_LOGF(LogMassIrisReplication, Log
								, "[RegProc] Proxy ReplicationConfig populated: CullDistance=%.1f StaticPriority=%.3f PrioritizerProfile=%ls"
								, Proxy->ReplicationConfig.CullDistance, Proxy->ReplicationConfig.StaticPriority
								, *Proxy->ReplicationConfig.PrioritizerProfile.ToString());
						}

						// Actor-rep concerns (reading the entity's FMassNetworkIDFragment into
						// Proxy->EntityNetID) live in the MassIrisRepresentationReplication
						// companion plugin. Subscribers must do read-only entity access only -
						// we're inside ForEachEntityChunk.
						NetSubsystem->OnServerProxyAllocated.Broadcast(Entity, Proxy);
					}
				}

				// Register with Iris (or retry if bridge wasn't available on first attempt).
				if (RepFragment.ProxyPoolIndex != INDEX_NONE && !RepFragment.bRegisteredWithIris && Bridge)
				{
					UMassNetGenericProxy* Proxy = NetSubsystem->GetProxy(RepFragment.ProxyPoolIndex);
					if (Proxy)
					{
						UObjectReplicationBridge::FRootObjectReplicationParams Params;
						Params.bNeedsWorldLocationUpdate = true;
						// 0 = poll every frame (per ObjectReplicationBridgeConfig). Push-model dirtiness
						// handled via MARK_PROPERTY_DIRTY in CommitStateForReplication().
						Params.PollFrequency = 0.0f;

						// UEngineReplicationBridge's default ShouldSpatialize heuristic only opts AActor
						// subclasses into the spatial filter (EngineReplicationBridge.cpp:242). UMassNetGenericProxy
						// is a UObject, so without this override our proxies get bNeedsWorldLocationUpdate=true
						// (location tracked) and the spatial prioritizer (order by distance) but NO spatial filter
						// - the per-object cull distance we feed via GetWorldInfo sits in FWorldLocations unused.
						// Opt in explicitly to UObjectReplicationBridgeConfig::DefaultSpatialFilterName ("Spatial"
						// in BaseEngine.ini -> UNetObjectGridWorldLocFilter).
						Params.bUseExplicitDynamicFilter = true;
						Params.ExplicitDynamicFilterName = TEXT("Spatial");

						// TODO: migrate to the FRootObjectReplicationParams-less overload; per-object
						// world-loc / filter / prioritizer config will move into UMassNetObjectFactory.
						PRAGMA_DISABLE_DEPRECATION_WARNINGS
						const UE::Net::FNetRefHandle Handle = Bridge->StartReplicatingRootObject(
							Proxy, Params, NetSubsystem->GetFactoryId());
						PRAGMA_ENABLE_DEPRECATION_WARNINGS

						RepFragment.bRegisteredWithIris = Handle.IsValid();
						if (Handle.IsValid())
						{
							// Capture the Iris handle so deregistration can use the handle-based
							// StopReplicatingNetObject overload regardless of whether the proxy
							// UObject is still reachable at observer time.
							RepFragment.IrisHandle = Handle;
							// Mirror the registration state onto the proxy so it tracks its own Iris
							// registration (FreeProxy/Deinitialize in the server subsystem rely on this).
							Proxy->bRegisteredWithIris = true;
							++TotalIrisRegistered;

							// Apply per-trait priority policy (last-write-wins per Iris semantics:
							// SetStaticPriority and SetPrioritizer overwrite whichever was set previously).
							// UReplicationBridge::GetReplicationSystem is protected, so we look the
							// system up by the handle's system id via the public free function.
							if (UReplicationSystem* RepSys = UE::Net::GetReplicationSystem(Handle.GetReplicationSystemId()))
							{
								const FMassNetReplicationConfig& Cfg = Proxy->ReplicationConfig;
								if (Cfg.StaticPriority > 0.f)
								{
									RepSys->SetStaticPriority(Handle, Cfg.StaticPriority);
								}
								else if (!Cfg.PrioritizerProfile.IsNone())
								{
									const UE::Net::FNetObjectPrioritizerHandle PrioH =
										RepSys->GetPrioritizerHandle(Cfg.PrioritizerProfile);
									if (PrioH != UE::Net::InvalidNetObjectPrioritizerHandle)
									{
										RepSys->SetPrioritizer(Handle, PrioH);
									}
									else
									{
										UE_LOGF(LogMassIrisReplication, Warning
											, "[RegProc] PrioritizerProfile '%ls' not found in NetObjectPrioritizerDefinitions; "
											"falling through to class-config default for entity %ls."
											, *Cfg.PrioritizerProfile.ToString(), *Context.GetEntity(i).DebugGetDescription());
									}
								}
								// else: leave class-config default in place.
							}
						}
						else
						{
							++TotalIrisFailed;
						}
					}
				}
				else if (RepFragment.ProxyPoolIndex != INDEX_NONE && !RepFragment.bRegisteredWithIris && !Bridge)
				{
					++TotalIrisFailed;
				}
			}
		});

	// Only surface the summary at Log when something actually changed this tick. At steady state the
	// processor still scans every replicated entity (a near-no-op), so logging unconditionally at Log
	// spammed one line per frame for the life of the session; idle ticks drop to Verbose.
	const bool bAnyActivity = TotalProfilesBuilt > 0 || TotalProxiesAllocated > 0
		|| TotalIrisRegistered > 0 || TotalIrisFailed > 0;
	if (bAnyActivity)
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[RegProc] Execute summary: Entities=%d, ProfilesBuilt=%d, ProxiesAllocated=%d, IrisRegistered=%d, IrisFailed=%d, Bridge=%s"
			, TotalEntitiesProcessed, TotalProfilesBuilt, TotalProxiesAllocated
			, TotalIrisRegistered, TotalIrisFailed
			, Bridge ? "VALID" : "NULL");
	}
	else if (TotalEntitiesProcessed > 0)
	{
		UE_LOGF(LogMassIrisReplication, Verbose
			, "[RegProc] Execute summary: Entities=%d (steady state, no changes), Bridge=%s"
			, TotalEntitiesProcessed, Bridge ? "VALID" : "NULL");
	}
}

//----------------------------------------------------------------------//
//  UMassNetProxySyncProcessor
//----------------------------------------------------------------------//
UMassNetProxySyncProcessor::UMassNetProxySyncProcessor()
	: SyncQuery(*this)
{
	// GT-only because CommitStateForReplication calls MARK_PROPERTY_DIRTY_FROM_NAME, and
	// Iris push-model dirty marking is currently GT-only. Removing this flag is the largest
	// single perf win for crowd-scale workloads but depends on Iris adding a thread-safe
	// push-dirty path; track upstream.
	bRequiresGameThreadExecution = true;
	bAutoRegisterWithProcessingPhases = true;
	ProcessingPhase = EMassProcessingPhase::PostPhysics;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Server);

	// No ExecuteAfter(RegistrationProcessor): Execute hints only order processors WITHIN a phase.
	// Sync runs in PostPhysics and Reg in PrePhysics, so the phase ordering alone guarantees
	// Reg-before-Sync. A cross-phase hint is a no-op that would mislead if a phase is moved.
}

void UMassNetProxySyncProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	// FMassNetReplicationFragment is requested ReadOnly, but Execute writes shared proxy state
	// (Proxy->StateBuffer, Proxy->WorldLocation) through the subsystem - writes the Mass dependency
	// solver cannot see. Safe only because this processor is bRequiresGameThreadExecution = true.
	SyncQuery.AddRequirement<FMassNetReplicationFragment>(EMassFragmentAccess::ReadOnly);
	SyncQuery.AddTagRequirement<FMassNetReplicatedTag>(EMassFragmentPresence::All);
	SyncQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	SyncQuery.RegisterWithProcessor(*this);
}

void UMassNetProxySyncProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	UWorld* World = Owner.GetWorld();
	NetSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(World);
	UE_LOGF(LogMassIrisReplication, Log
		, "[SyncProc] InitializeInternal: NetSubsystem=%s"
		, NetSubsystem ? "VALID" : "NULL");
}

void UMassNetProxySyncProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (!NetSubsystem)
	{
		return;
	}

	int32 TotalSynced = 0;
	int32 TotalDirty = 0;
	int32 TotalSkipped = 0;

	SyncQuery.ForEachEntityChunk(Context
		, [this, &EntityManager, &TotalSynced, &TotalDirty, &TotalSkipped](FMassExecutionContext& Context)
		{
			const TConstArrayView<FMassNetReplicationFragment> RepFragments = Context.GetFragmentView<FMassNetReplicationFragment>();
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const bool bHasTransform = TransformFragments.Num() > 0;
			const int32 NumEntities = Context.GetNumEntities();

			for (int32 i = 0; i < NumEntities; ++i)
			{
				const FMassNetReplicationFragment& RepFragment = RepFragments[i];
				if (RepFragment.ProxyPoolIndex == INDEX_NONE)
				{
					++TotalSkipped;
					continue;
				}

				UMassNetGenericProxy* Proxy = NetSubsystem->GetProxy(RepFragment.ProxyPoolIndex);
				if (!Proxy || !Proxy->Profile.IsValid())
				{
					++TotalSkipped;
					continue;
				}

				const FMassNetReplicationProfile& Profile = *Proxy->Profile;
				const FMassEntityHandle Entity = Context.GetEntity(i);

				const FMassEntityView EntityView(EntityManager, Entity);

				// Mirror the client-side bounds check (ApplyProxyStateToEntity).
				// Bound on Profile.SlotSize (the replicated size), which is <= StateBuffer.Num():
				// a proxy recycled from a larger schema keeps the high-water StateBuffer allocation
				// (InitForSchema does not shrink), so StateBuffer.Num() would over-estimate the
				// writable region. SlotSize is the size this profile actually replicates.
				const int32 StateBufferSize = static_cast<int32>(Profile.SlotSize);
				uint32 BufferOffset = 0;
				bool bAbortPack = false;
				// Fragments holding object references, with null data for absent ones so their slots are cleared.
				TArray<TPair<const FMassNetFragmentFieldDesc*, const uint8*>, TInlineAllocator<4>> ObjectRefFragments;
				for (const FMassNetFragmentFieldDesc& FragDesc : Profile.Fragments)
				{
					if (bAbortPack)
					{
						break;
					}

					FStructView FragView = EntityView.GetFragmentDataStruct(FragDesc.FragmentType);
					const uint8* FragmentData = FragView.GetMemory();
					if (!FragDesc.ObjectRefFields.IsEmpty())
					{
						ObjectRefFragments.Emplace(&FragDesc, FragmentData);
					}

					if (!FragmentData)
					{
						// Absent fragment: we skip the write but still advance past its slot, so the
						// offset bump needs the same overrun guard as the present-fragment writes below.
						if (BufferOffset + FragDesc.TotalFieldSize > static_cast<uint32>(StateBufferSize))
						{
							UE_LOGF(LogMassIrisReplication, Warning
								, "[SyncProc] Absent-fragment buffer overrun at offset %u (slot %u, buffer %d). "
									 "SchemaId=0x%08X entity=%ls. Aborting sync for this proxy."
								, BufferOffset, FragDesc.TotalFieldSize, StateBufferSize
								, Profile.SchemaId, *Entity.DebugGetDescription());
							bAbortPack = true;
							break;
						}
						BufferOffset += FragDesc.TotalFieldSize;
						continue;
					}

					if (FragDesc.Serializer)
					{
						if (BufferOffset + FragDesc.TotalFieldSize > static_cast<uint32>(StateBufferSize))
						{
							UE_LOGF(LogMassIrisReplication, Warning
								, "[SyncProc] Custom-serializer buffer overrun at offset %u (slot %u, buffer %d). "
									 "SchemaId=0x%08X entity=%ls. Aborting sync for this proxy."
								, BufferOffset, FragDesc.TotalFieldSize, StateBufferSize
								, Profile.SchemaId, *Entity.DebugGetDescription());
							// break exits the outer fragment loop directly; the POD overrun path
							// below uses an inner-loop break that falls through to the outer top
							// guard on the next iteration. Both reach the post-loop
							// `if (bAbortPack)` skip-this-entity branch via different routes.
							bAbortPack = true;
							break;
						}
						FragDesc.Serializer->Pack(FragmentData, Proxy->StateBuffer.GetData() + BufferOffset);
						BufferOffset += FragDesc.TotalFieldSize;
					}
					else
					{
						for (const FProperty* Prop : FragDesc.Properties)
						{
							if (BufferOffset + Prop->GetSize() > static_cast<uint32>(StateBufferSize))
							{
								UE_LOGF(LogMassIrisReplication, Warning
									, "[SyncProc] POD buffer overrun at offset %u (prop %ls size %d, buffer %d). "
										 "SchemaId=0x%08X entity=%ls. Aborting sync for this proxy."
									, BufferOffset, *Prop->GetName(), Prop->GetSize(), StateBufferSize
									, Profile.SchemaId, *Entity.DebugGetDescription());
								bAbortPack = true;
								break;
							}
							const void* PropSrc = Prop->ContainerPtrToValuePtr<void>(FragmentData);
							void* PropDst = Proxy->StateBuffer.GetData() + BufferOffset;
							FMemory::Memcpy(PropDst, PropSrc, Prop->GetSize());
							BufferOffset += Prop->GetSize();
						}
					}
				}
				if (bAbortPack)
				{
					++TotalSkipped;
					continue;
				}

				// Written once the state pack has completed, so an aborted pack leaves the references untouched too.
				Proxy->WriteObjectRefs(ObjectRefFragments);

				// Commit the staging buffer to the replicated UPROPERTY via push model.
				Proxy->CommitStateForReplication();
				if (Proxy->bStateDirty)
				{
					++TotalDirty;
				}

				if (bHasTransform)
				{
					Proxy->WorldLocation = TransformFragments[i].GetTransform().GetLocation();
				}

				++TotalSynced;
			}
		});

	// Per-instance counter - function-local statics would fold cadence across processor
	// instances and PIE worlds.
	if ((SyncLogCounter++ % 60) == 0 && (TotalSynced > 0 || TotalSkipped > 0))
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[SyncProc] Execute summary: Synced=%d, Dirty=%d, Skipped=%d"
			, TotalSynced, TotalDirty, TotalSkipped);
	}
}

//----------------------------------------------------------------------//
//  UMassNetClientApplyProcessor
//----------------------------------------------------------------------//
UMassNetClientApplyProcessor::UMassNetClientApplyProcessor()
{
	// GT-only because TickClientProxies -> ApplyProxyStateToEntity calls
	// FMassEntityManager::GetMutableEntityManager and writes fragment memory; the latter
	// is safe outside GT only with explicit fragment-write reservations on a query, which
	// this processor doesn't have (it iterates the subsystem's proxy list directly).
	bRequiresGameThreadExecution = true;
	bAutoRegisterWithProcessingPhases = true;
	// PrePhysics: apply replicated server state BEFORE the interpolation processor runs
	// in the Movement group. This way, interpolation reads the latest server snapshot
	// and advances the position smoothly between updates. If this ran after interpolation
	// (e.g., PostPhysics), it would overwrite the interpolated position every frame.
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Client);

	// This processor has no entity queries - it iterates client proxies via the subsystem.
	// Prevent the dependency solver from pruning it (default behavior for queryless processors).
	QueryBasedPruning = EMassQueryBasedPruning::Never;
}

void UMassNetClientApplyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	// No entity queries - this processor iterates client proxies via the subsystem.
	UE_LOGF(LogMassIrisReplication, Log
		, "[ClientApplyProc] ConfigureQueries: No entity queries (proxy-driven)");
}

void UMassNetClientApplyProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	UWorld* World = Owner.GetWorld();
	NetSubsystem = UWorld::GetSubsystem<UMassNetClientSubsystem>(World);
	UE_LOGF(LogMassIrisReplication, Log
		, "[ClientApplyProc] InitializeInternal: NetSubsystem=%s"
		, NetSubsystem ? "VALID" : "NULL");
}

void UMassNetClientApplyProcessor::Execute(FMassEntityManager& /*EntityManager*/, FMassExecutionContext& /*Context*/)
{
	if (NetSubsystem)
	{
		NetSubsystem->TickClientProxies();
	}
}

//----------------------------------------------------------------------//
//  UMassNetDeregistrationObserver
//----------------------------------------------------------------------//
UMassNetDeregistrationObserver::UMassNetDeregistrationObserver()
	: ObserverQuery(*this)
{
	ObservedTypes = {FMassNetReplicationFragment::StaticStruct()};
	ObservedOperations = EMassObservedOperationFlags::Remove;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);
	// GT-only because Bridge->StopReplicatingNetRefHandle is GT-only by Iris contract.
	bRequiresGameThreadExecution = true;
}

void UMassNetDeregistrationObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	ObserverQuery.AddRequirement<FMassNetReplicationFragment>(EMassFragmentAccess::ReadOnly);
	ObserverQuery.RegisterWithProcessor(*this);
}

void UMassNetDeregistrationObserver::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& /*EntityManager*/)
{
	UWorld* World = Owner.GetWorld();
	NetSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(World);
}

void UMassNetDeregistrationObserver::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (!NetSubsystem)
	{
		return;
	}

	UObjectReplicationBridge* Bridge = NetSubsystem->GetBridge();

	ObserverQuery.ForEachEntityChunk(Context
		, [this, Bridge](FMassExecutionContext& Context)
		{
			const TConstArrayView<FMassNetReplicationFragment> RepFragments = Context.GetFragmentView<FMassNetReplicationFragment>();
			const int32 NumEntities = Context.GetNumEntities();

			for (int32 i = 0; i < NumEntities; ++i)
			{
				const FMassNetReplicationFragment& RepFragment = RepFragments[i];
				if (RepFragment.ProxyPoolIndex != INDEX_NONE)
				{
					UE_LOGF(LogMassIrisReplication, Log
						, "[DeregObserver] Entity removed: PoolIndex=%d bRegistered=%d"
						, RepFragment.ProxyPoolIndex, RepFragment.bRegisteredWithIris);

					if (Bridge && RepFragment.bRegisteredWithIris && RepFragment.IrisHandle.IsValid())
					{
						// Handle-based overload. Doesn't depend on the proxy pointer still
						// resolving - covers the teardown-ordering window where the subsystem's
						// Deinitialize has already cleared ProxyPool.
						Bridge->StopReplicatingNetRefHandle(RepFragment.IrisHandle, EEndReplicationFlags::Destroy);
					}
					else if (RepFragment.bRegisteredWithIris && RepFragment.IrisHandle.IsValid() && !Bridge)
					{
						// GetBridge() returns null ONLY when World/NetDriver/ReplicationSystem is gone,
						// i.e. the whole replication system is being torn down - so there are no live
						// Iris handles to leak and the registration processor isn't recycling slots into
						// a live Iris. Freeing the proxy without StopReplicating is therefore safe here.
						// The log fires only on this unexpected combination so a future invariant break
						// (a still-registered handle with no bridge during normal operation) surfaces.
						UE_LOGF(LogMassIrisReplication, Warning
							, "[DeregObserver] Registered handle but no bridge for PoolIndex=%d - "
							"expected only during replication-system teardown. Freeing proxy without StopReplicating."
							, RepFragment.ProxyPoolIndex);
					}

					// Unconditional: the proxy slot must be returned to the pool regardless of bridge state.
					NetSubsystem->FreeProxy(RepFragment.ProxyPoolIndex);
				}
			}
		});
}
