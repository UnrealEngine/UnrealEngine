// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PossessionRelevancySubsystem.h"

#include "Agent/VerseAgent.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Player/VersePlayer.h"
#include "PossessableComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PossessionRelevancySubsystem)

namespace UE::SceneGraphConfig
{
	static bool bPossessionRelevancyEnabled = true;
	static FAutoConsoleVariableRef CVarPossessionRelevancyEnabled(
		TEXT("Entity.Net.PossessionRelevancy.Enabled"),
		bPossessionRelevancyEnabled,
		TEXT("Enable possession-based Scene Graph network relevancy. When disabled, existing possession ")
		TEXT("inclusion groups are removed before the next replication flush and no new overrides are applied. ")
		TEXT("Re-enabling restores overrides from current possessions. Default: 1 (enabled)."),
		ECVF_Default);
}

void UPossessionRelevancySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	AddedHandle = verse::possessable_component::OnAddedToSceneNative().AddUObject(this, &UPossessionRelevancySubsystem::OnPossessableAdded);
	RemovingHandle = verse::possessable_component::OnRemovingFromSceneNative().AddUObject(this, &UPossessionRelevancySubsystem::OnPossessableRemoving);
	PreTickFlushHandle = GetWorld()->OnPreTickFlush().AddUObject(this, &UPossessionRelevancySubsystem::UpdateRelevancy);
}

void UPossessionRelevancySubsystem::Deinitialize()
{
	GetWorld()->OnPreTickFlush().Remove(PreTickFlushHandle);
	verse::possessable_component::OnAddedToSceneNative().Remove(AddedHandle);
	verse::possessable_component::OnRemovingFromSceneNative().Remove(RemovingHandle);
	for (FConnectionRelevancy& Relevancy : Connections)
	{
		ReleaseGroup(Relevancy);
	}
	Connections.Empty();
	ScenePossessables.Empty();
	Super::Deinitialize();
}

bool UPossessionRelevancySubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UPossessionRelevancySubsystem::OnPossessableAdded(verse::possessable_component& Possessable)
{
	if (Possessable.GetWorld() == GetWorld())
	{
		ScenePossessables.Add(&Possessable);
	}
}

void UPossessionRelevancySubsystem::OnPossessableRemoving(verse::possessable_component& Possessable)
{
	ScenePossessables.Remove(&Possessable);
}

UPossessionRelevancySubsystem::FConnectionRelevancy* UPossessionRelevancySubsystem::FindOrAddConnection(UNetConnection& Connection, UReplicationSystem& ReplicationSystem)
{
	const UE::Net::FConnectionHandle ConnectionHandle = Connection.GetConnectionHandle();
	for (FConnectionRelevancy& Relevancy : Connections)
	{
		if (Relevancy.Connection == &Connection && Relevancy.ReplicationSystem == &ReplicationSystem && Relevancy.ConnectionHandle == ConnectionHandle)
		{
			return &Relevancy;
		}
	}

	const UE::Net::FNetObjectGroupHandle Group = ReplicationSystem.CreateGroup(NAME_None);
	if (!ensureMsgf(Group.IsValid(), TEXT("Could not create a possession relevancy group.")))
	{
		return nullptr;
	}
	if (!ensure(ReplicationSystem.AddInclusionFilterGroup(Group)))
	{
		ReplicationSystem.DestroyGroup(Group);
		return nullptr;
	}
	ReplicationSystem.SetGroupFilterStatus(Group, ConnectionHandle.GetParentConnectionId(), UE::Net::ENetFilterStatus::Allow);

	FConnectionRelevancy& Relevancy = Connections.AddDefaulted_GetRef();
	Relevancy.Connection = &Connection;
	Relevancy.ReplicationSystem = &ReplicationSystem;
	Relevancy.ConnectionHandle = ConnectionHandle;
	Relevancy.Group = Group;
	return &Relevancy;
}

void UPossessionRelevancySubsystem::ReleaseGroup(FConnectionRelevancy& Relevancy)
{
	if (UReplicationSystem* ReplicationSystem = Relevancy.ReplicationSystem.Get())
	{
		if (ReplicationSystem->IsValidGroup(Relevancy.Group))
		{
			ReplicationSystem->DestroyGroup(Relevancy.Group);
		}
	}
}

void UPossessionRelevancySubsystem::UpdateRelevancy(float /*DeltaSeconds*/)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPossessionRelevancySubsystem_UpdateRelevancy);

	using namespace UE::Net;

	const ENetMode NetMode = GetWorld()->GetNetMode();
	if (NetMode == NM_Client || NetMode == NM_Standalone || !UE::SceneGraphConfig::bPossessionRelevancyEnabled)
	{
		for (FConnectionRelevancy& Relevancy : Connections)
		{
			ReleaseGroup(Relevancy);
		}
		Connections.Reset();
		return;
	}

	for (FConnectionRelevancy& Relevancy : Connections)
	{
		Relevancy.PendingMembers.Reset();
	}

	// Gather at the replication boundary rather than changing Iris state inside transactional possession events.
	// Refreshing live handles also covers reparenting, component changes, and entities registered after possession.
	TArray<FNetRefHandle, TInlineAllocator<32>> CollectedHandles;
	for (TSet<TWeakObjectPtr<verse::possessable_component>>::TIterator It = ScenePossessables.CreateIterator(); It; ++It)
	{
		verse::possessable_component* Possessable = It->Get();
		if (!Possessable)
		{
			It.RemoveCurrent();
			continue;
		}
		if (!Possessable->IsSimulating().IsSet())
		{
			continue;
		}

		const TOptional<TNonNullPtr<verse::agent>>& Agent = Possessable->GetPossessingAgent();
		verse::player* Player = Agent.IsSet() ? Cast<verse::player>(Agent.GetValue().Get()) : nullptr;
		APlayerController* Controller = Player ? Player->GetPlayerController() : nullptr;
		UNetConnection* Connection = Controller ? Controller->GetNetConnection() : nullptr;
		if (!Connection || !Connection->GetConnectionHandle().IsValid())
		{
			continue;
		}
		UReplicationSystem* ReplicationSystem = FReplicationSystemUtil::GetReplicationSystem(Connection->GetDriver());
		if (!ReplicationSystem || !ReplicationSystem->IsServer())
		{
			continue;
		}
		UObjectReplicationBridge* Bridge = ReplicationSystem->GetReplicationBridge();
		if (!Bridge)
		{
			continue;
		}

		CollectedHandles.Reset();
		const auto AddEntity = [Bridge, &CollectedHandles](const verse::entity* Entity)
		{
			const FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(Entity);
			if (Handle.IsValid())
			{
				CollectedHandles.Add(Handle);
			}
		};

		verse::entity* Root = Possessable->GetEntity();
		AddEntity(Root);
		FForEachEntityHelper::VisitDescendants(Root, [&AddEntity](TNotNull<verse::entity*> Entity)
		{
			if (Entity->HasComponentOfType<verse::possessable_component>())
			{
				return FForEachEntityHelper::EControlFlow::StepOver;
			}
			AddEntity(Entity);
			return FForEachEntityHelper::EControlFlow::StepInto;
		});

		// An unreplicated subtree needs neither an inclusion group nor promotion of its ancestors.
		if (CollectedHandles.IsEmpty())
		{
			continue;
		}

		// Inclusion groups run after the parent grid filter, so promote creation ancestors explicitly.
		// Their other descendants are not included, and exclusion filters still take precedence.
		for (verse::entity* Ancestor = Root->GetParentNative(); Ancestor; Ancestor = Ancestor->GetParentNative())
		{
			AddEntity(Ancestor);
		}

		if (FConnectionRelevancy* Relevancy = FindOrAddConnection(*Connection, *ReplicationSystem))
		{
			for (const FNetRefHandle Handle : CollectedHandles)
			{
				Relevancy->PendingMembers.Add(Handle);
			}
		}
	}

	for (int32 Index = Connections.Num() - 1; Index >= 0; --Index)
	{
		FConnectionRelevancy& Relevancy = Connections[Index];
		UReplicationSystem* ReplicationSystem = Relevancy.ReplicationSystem.Get();
		if (!ReplicationSystem || Relevancy.PendingMembers.IsEmpty())
		{
			ReleaseGroup(Relevancy);
			Connections.RemoveAtSwap(Index);
			continue;
		}

		for (const FNetRefHandle Handle : Relevancy.Members)
		{
			if (!Relevancy.PendingMembers.Contains(Handle))
			{
				ReplicationSystem->RemoveFromGroup(Relevancy.Group, Handle);
			}
		}
		for (const FNetRefHandle Handle : Relevancy.PendingMembers)
		{
			// Iris can remove membership during replication teardown and later reuse the same handle.
			if (!ReplicationSystem->IsInGroup(Relevancy.Group, Handle))
			{
				ReplicationSystem->AddToGroup(Relevancy.Group, Handle);
			}
		}
		Swap(Relevancy.Members, Relevancy.PendingMembers);
	}
}
