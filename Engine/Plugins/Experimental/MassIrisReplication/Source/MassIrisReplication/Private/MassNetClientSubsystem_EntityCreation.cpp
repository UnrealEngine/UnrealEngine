// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetClientSubsystem.h"

#include "Containers/ArrayView.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/Element.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityUtils.h"
#include "Mass/EntityView.h"
#include "MassEntitySubsystem.h"
#include "MassEntityTemplate.h"
#include "MassNetProxy.h"
#include "MassNetSimulationTagRegistry.h"
#include "MassSpawnerSubsystem.h"
#include "UObject/UnrealType.h"

namespace UE::MassNetClientEntity
{
	static float GPendingCreationWarnSeconds = 5.f;
	static FAutoConsoleVariableRef CVarPendingCreationWarnSeconds(
		TEXT("mass.IrisReplication.PendingClientCreationWarnSeconds")
		, GPendingCreationWarnSeconds
		, TEXT("Seconds client proxies may wait for template registration before the subsystem warns once. 0 disables the warning."));

	static FMassArchetypeCompositionDescriptor CachedSimulationTags;
	static uint32 CachedTagGeneration = MAX_uint32;

	// Registry changes and client creation both run on the game thread. Keyed on the registry
	// generation, which bumps on every tag set mutation.
	static const FMassArchetypeCompositionDescriptor& GetSimulationTagsToStrip()
	{
		const FMassNetSimulationTagRegistry& Registry = FMassNetSimulationTagRegistry::Get();
		if (Registry.GetGeneration() != CachedTagGeneration)
		{
			CachedSimulationTags = FMassArchetypeCompositionDescriptor();
			for (const UScriptStruct* TagType : Registry.GetTags())
			{
				CachedSimulationTags.GetElementsBitSet().Add(TagType);
			}
			CachedTagGeneration = Registry.GetGeneration();
		}
		return CachedSimulationTags;
	}

	/** Copies the creation header's initial-only bytes into the entity's fragments, in profile order. */
	static void ApplyInitialFieldBlob(const UMassNetGenericProxy& Proxy, const FMassEntityView& EntityView)
	{
		const uint8* BlobData = Proxy.InitialFieldBlob.GetData();
		const uint32 BlobSize = static_cast<uint32>(Proxy.InitialFieldBlob.Num());
		uint32 BlobOffset = 0;

		for (const FMassNetFragmentFieldDesc& FragmentDescription : Proxy.Profile->Fragments)
		{
			uint8* FragmentData = EntityView.GetFragmentDataStruct(FragmentDescription.FragmentType).GetMemory();
			for (const FProperty* Property : FragmentDescription.InitialOnlyProperties)
			{
				const uint32 Size = static_cast<uint32>(Property->GetSize());
				if (Size > BlobSize - BlobOffset)
				{
					UE_LOGF(LogMassIrisReplication, Warning
						, "[ClientSubsystem] Initial-blob overrun at %u (size %u, blob %u). Aborting apply."
						, BlobOffset, Size, BlobSize);
					return;
				}
				if (FragmentData)
				{
					void* Destination = Property->ContainerPtrToValuePtr<void>(FragmentData);
					FMemory::Memcpy(Destination, BlobData + BlobOffset, Size);
				}
				BlobOffset += Size;
			}
		}
	}
}

bool UMassNetClientSubsystem::TryBeginCreationPass(FClientEntityCreationPass& OutPass)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->bIsTearingDown)
	{
		return false;
	}

	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (EntitySubsystem == nullptr)
	{
		return false;
	}

	// Direct structural mutation is licensed only on the game thread with no processing in flight.
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	if (EntityManager.RequiresDeferredCommands())
	{
		return false;
	}

	OutPass.World = World;
	OutPass.EntityManager = &EntityManager;
	OutPass.SpawnerSubsystem = World->GetSubsystem<UMassSpawnerSubsystem>();
	return true;
}

void UMassNetClientSubsystem::CreateClientEntities(
	TConstArrayView<TWeakObjectPtr<UMassNetGenericProxy>> Proxies, const FClientEntityCreationPass& Pass)
{
	FMassEntityManager& EntityManager = *Pass.EntityManager;

	// Proxies sharing a template spawn in one batch, so each spawn call's per-fragment-type setup is
	// paid once per template.
	struct FTemplateBatch
	{
		const FMassEntityTemplate* Template = nullptr;
		TArray<UMassNetGenericProxy*, TInlineAllocator<32>> Proxies;
	};
	TArray<FTemplateBatch, TInlineAllocator<4>> TemplateBatches;
	TArray<UMassNetGenericProxy*, TInlineAllocator<8>> ProfileOnlyProxies;
	TArray<TWeakObjectPtr<UMassNetGenericProxy>, TInlineAllocator<32>> AttachedProxies;
	TArray<FMassEntityTemplateID, TInlineAllocator<4>> MissingTemplateIDs;

	for (const TWeakObjectPtr<UMassNetGenericProxy>& WeakProxy : Proxies)
	{
		UMassNetGenericProxy* Proxy = WeakProxy.Get();
		if (Proxy == nullptr || !Proxy->bClientCreationPending || !Proxy->Profile.IsValid())
		{
			continue;
		}
		if (Proxy->ClientEntityHandle.IsValid())
		{
			Proxy->bClientCreationPending = false;
			continue;
		}

		if (!Proxy->TemplateConfigGuid.IsValid())
		{
			// Template-less senders describe their entities by replication profile only.
			ProfileOnlyProxies.Add(Proxy);
			continue;
		}

		if (Pass.SpawnerSubsystem == nullptr)
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[ClientSubsystem] No UMassSpawnerSubsystem in this world. Dropping client entity "
					 "creation for Proxy=%ls TemplateGuid=%ls"
				, *GetNameSafe(Proxy), *Proxy->TemplateConfigGuid.ToString());
			Proxy->bClientCreationPending = false;
			continue;
		}

		const FMassEntityTemplateID BaseID = FMassEntityTemplateIDFactory::Make(Proxy->TemplateConfigGuid);
		const FMassEntityTemplateID TemplateID = Proxy->TemplateFlavorHash != 0
			? FMassEntityTemplateIDFactory::MakeFlavor(BaseID, static_cast<int32>(Proxy->TemplateFlavorHash))
			: BaseID;
		if (MissingTemplateIDs.Contains(TemplateID))
		{
			PendingClientProxies.Add(Proxy);
			continue;
		}

		const FMassEntityTemplate* EntityTemplate = Pass.SpawnerSubsystem->GetMassEntityTemplate(TemplateID);
		if (EntityTemplate == nullptr || !EntityTemplate->IsValid())
		{
			// A profile-only entity omits client-local visualization fragments, so wait here until
			// the feature that registers this template activates.
			MissingTemplateIDs.Add(TemplateID);
			PendingClientProxies.Add(Proxy);
			continue;
		}

		FTemplateBatch* Batch = TemplateBatches.FindByPredicate(
			[EntityTemplate](const FTemplateBatch& Candidate)
			{
				return Candidate.Template == EntityTemplate;
			});
		if (Batch == nullptr)
		{
			Batch = &TemplateBatches.AddDefaulted_GetRef();
			Batch->Template = EntityTemplate;
		}
		Batch->Proxies.Add(Proxy);
	}

	if (TemplateBatches.IsEmpty() && ProfileOnlyProxies.IsEmpty())
	{
		return;
	}

	{
		// One creation context spans every spawn, the tag strip and the initial-blob apply, so add
		// observers run once for the pass and see the final composition carrying its wire values.
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext =
			EntityManager.GetOrMakeCreationContext();

		TArray<FMassEntityHandle, TInlineAllocator<32>> SpawnedEntities;
		for (FTemplateBatch& Batch : TemplateBatches)
		{
			TArray<FMassEntityHandle> BatchEntities;
			Pass.SpawnerSubsystem->SpawnEntities(*Batch.Template
				, static_cast<uint32>(Batch.Proxies.Num()), BatchEntities);

			if (BatchEntities.Num() < Batch.Proxies.Num())
			{
				UE_LOGF(LogMassIrisReplication, Warning
					, "[ClientSubsystem] SpawnEntities produced %d of %d requested entities. Dropping "
						 "client entity creation for the shortfall."
					, BatchEntities.Num(), Batch.Proxies.Num());
			}

			for (int32 Index = 0; Index < Batch.Proxies.Num(); ++Index)
			{
				UMassNetGenericProxy* Proxy = Batch.Proxies[Index];
				Proxy->bClientCreationPending = false;
				if (BatchEntities.IsValidIndex(Index))
				{
					Proxy->ClientEntityHandle = BatchEntities[Index];
					AttachedProxies.Add(Proxy);
				}
			}

			SpawnedEntities.Append(BatchEntities);
		}

		const FMassArchetypeCompositionDescriptor& SimulationTags =
			UE::MassNetClientEntity::GetSimulationTagsToStrip();
		if (!SpawnedEntities.IsEmpty() && !SimulationTags.IsEmpty())
		{
			TArray<FMassArchetypeEntityCollection> EntityCollections;
			UE::Mass::Utils::CreateEntityCollections(EntityManager, SpawnedEntities
				, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
			EntityManager.BatchChangeCompositionForEntities(EntityCollections, FMassElementBitSet()
				, SimulationTags.GetElementsBitSet());
		}

		for (UMassNetGenericProxy* Proxy : ProfileOnlyProxies)
		{
			// SpawnClientEntity logs its own cause and every one of them is permanent for this world,
			// so a failure here leaves the proxy out of the retry queue.
			Proxy->ClientEntityHandle = SpawnClientEntity(*Proxy->Profile);
			Proxy->bClientCreationPending = false;
			if (Proxy->ClientEntityHandle.IsValid())
			{
				AttachedProxies.Add(Proxy);
			}
		}

		// Header fields must survive any wait for template registration and apply only once.
		for (const TWeakObjectPtr<UMassNetGenericProxy>& WeakProxy : AttachedProxies)
		{
			UMassNetGenericProxy* Proxy = WeakProxy.Get();
			if (Proxy == nullptr)
			{
				continue;
			}

			if (Proxy->InitialFieldBlob.Num() != static_cast<int32>(Proxy->Profile->InitialOnlySize))
			{
				// A partial blob would leave initial-only fields half-written, so reject it outright.
				UE_LOGF(LogMassIrisReplication, Warning
					, "[ClientSubsystem] Initial-blob size mismatch - blob %d bytes, profile expects %u. "
						 "Skipping initial-only apply for TemplateId=%u SchemaId=0x%08X."
					, Proxy->InitialFieldBlob.Num(), Proxy->Profile->InitialOnlySize
					, Proxy->TemplateId, Proxy->Profile->SchemaId);
				continue;
			}

			if (Proxy->Profile->InitialOnlySize > 0 && EntityManager.IsEntityValid(Proxy->ClientEntityHandle))
			{
				UE::MassNetClientEntity::ApplyInitialFieldBlob(*Proxy
					, FMassEntityView(EntityManager, Proxy->ClientEntityHandle));
			}
		}
	}

	// Broadcast after the creation context has released, so subscribers see entities whose add
	// observers have already run. Iris may have delivered updates during the wait; its dirty flag is
	// left intact and TickClientProxies applies the newest buffer once the entity is attached.
	for (const TWeakObjectPtr<UMassNetGenericProxy>& WeakProxy : AttachedProxies)
	{
		if (UMassNetGenericProxy* Proxy = WeakProxy.Get())
		{
			OnClientProxyAttached.Broadcast(Proxy);
		}
	}
}

void UMassNetClientSubsystem::ReportSlowPendingCreation(float DeltaSeconds)
{
	const float WarnSeconds = UE::MassNetClientEntity::GPendingCreationWarnSeconds;
	if (WarnSeconds <= 0.f || PendingClientProxies.IsEmpty())
	{
		PendingTemplateWaits.Reset();
		return;
	}

	for (FPendingTemplateWait& Wait : PendingTemplateWaits)
	{
		Wait.NumQueuedProxies = 0;
	}

	for (const TWeakObjectPtr<UMassNetGenericProxy>& WeakProxy : PendingClientProxies)
	{
		const UMassNetGenericProxy* Proxy = WeakProxy.Get();
		if (Proxy == nullptr || !Proxy->bClientCreationPending || !Proxy->TemplateConfigGuid.IsValid())
		{
			continue;
		}

		FPendingTemplateWait* Wait = PendingTemplateWaits.FindByPredicate(
			[Proxy](const FPendingTemplateWait& Candidate)
			{
				return Candidate.TemplateConfigGuid == Proxy->TemplateConfigGuid
					&& Candidate.TemplateFlavorHash == Proxy->TemplateFlavorHash;
			});
		if (Wait == nullptr)
		{
			Wait = &PendingTemplateWaits.AddDefaulted_GetRef();
			Wait->TemplateConfigGuid = Proxy->TemplateConfigGuid;
			Wait->TemplateFlavorHash = Proxy->TemplateFlavorHash;
		}
		++Wait->NumQueuedProxies;
	}

	PendingTemplateWaits.RemoveAllSwap(
		[](const FPendingTemplateWait& Wait)
		{
			return Wait.NumQueuedProxies == 0;
		});

	for (FPendingTemplateWait& Wait : PendingTemplateWaits)
	{
		Wait.WaitSeconds += DeltaSeconds;
		if (Wait.bReported || Wait.WaitSeconds < WarnSeconds)
		{
			continue;
		}

		Wait.bReported = true;
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ClientSubsystem] Client entity creation still waiting on template registration after %.1fs. "
				 "TemplateGuid=%ls FlavorHash=%u QueuedProxies=%d"
			, Wait.WaitSeconds, *Wait.TemplateConfigGuid.ToString(), Wait.TemplateFlavorHash
			, Wait.NumQueuedProxies);
	}
}

void UMassNetClientSubsystem::RegisterClientProxy(UMassNetGenericProxy* Proxy)
{
	if (bDeinitialized || !IsValid(Proxy) || ClientProxies.Contains(Proxy))
	{
		return;
	}

	if (!Proxy->Profile.IsValid())
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ClientSubsystem] Profile is not valid for Proxy=%ls TemplateId=%u. Cannot create client entity."
			, *GetNameSafe(Proxy), Proxy->TemplateId);
		return;
	}

	ClientProxies.Add(Proxy);
	UE_LOGF(LogMassIrisReplication, Log
		, "[ClientSubsystem] RegisterClientProxy: Proxy=%ls, TotalClientProxies=%d"
		, *GetNameSafe(Proxy), ClientProxies.Num());

	Proxy->bClientCreationPending = true;

	const TWeakObjectPtr<UMassNetGenericProxy> SingleProxy[] = { Proxy };
	FClientEntityCreationPass Pass;
	if (TryBeginCreationPass(Pass))
	{
		CreateClientEntities(SingleProxy, Pass);
	}
	else
	{
		PendingClientProxies.Add(Proxy);
	}

	if (Proxy->bClientCreationPending)
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[ClientSubsystem] Deferring client entity creation: Proxy=%ls TemplateGuid=%ls FlavorHash=%u"
			, *GetNameSafe(Proxy), *Proxy->TemplateConfigGuid.ToString(), Proxy->TemplateFlavorHash);
	}
}

void UMassNetClientSubsystem::UnregisterClientProxy(UMassNetGenericProxy* Proxy)
{
	if (Proxy)
	{
		// Clearing the flag is what cancels creation. A pass already reading the queue skips the
		// proxy on sight, so removing the entry here is only about keeping the queue short.
		Proxy->bClientCreationPending = false;
	}
	PendingClientProxies.RemoveSwap(Proxy);

	const int32 Removed = ClientProxies.RemoveSingle(Proxy);
	if (Removed > 0)
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[ClientSubsystem] UnregisterClientProxy: Proxy=%ls, TotalClientProxies=%d"
			, *GetNameSafe(Proxy), ClientProxies.Num());
	}
}

void UMassNetClientSubsystem::OnWorldPreActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
{
	if (World != GetWorld())
	{
		return;
	}

	if (!PendingClientProxies.IsEmpty())
	{
		FClientEntityCreationPass Pass;
		if (TryBeginCreationPass(Pass))
		{
			// The pass refills PendingClientProxies, and attach subscribers can queue or unregister
			// proxies while it runs, so it reads from a buffer the subsystem keeps across frames.
			Swap(PendingClientProxies, PendingProxiesScratch);
			PendingClientProxies.Reset();
			CreateClientEntities(PendingProxiesScratch, Pass);
			PendingProxiesScratch.Reset();
		}
	}

	// Called on every tick so the wait timer clears as soon as the queue drains.
	ReportSlowPendingCreation(DeltaSeconds);
}
