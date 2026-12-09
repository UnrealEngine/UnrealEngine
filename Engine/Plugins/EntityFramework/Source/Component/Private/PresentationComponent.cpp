// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresentationComponent.h"

#include "Algo/Unique.h"
#include "Component.gen.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Entity.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Misc/Optional.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Player/VersePlayer.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraph.presentation_component.gen.ipp"
#include "VerseVM/VVMVerseEnum.h"

DEFINE_LOG_CATEGORY(LogPresentationComponent)

namespace verse
{

	void SceneGraph::operator_U_2eSetPresentableToPlayers_U(TNonNullPtr<entity> Entity, TOptional<TArray<TNonNullPtr<player>>> const& Players)
	{
		if (Players.IsSet())
		{
			presentation_component* PresentationComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<presentation_component>(Entity);
			PresentationComponent->SetPresentableTo(Players.GetValue());
		}
		else
		{
			if (presentation_component* PresentationComponent = Entity->GetComponentByType<presentation_component>())
			{
				UE::SceneGraphAPI::RemoveComponent(Entity, PresentationComponent);
			}
		}
	}

	TOptional<TArray<TNonNullPtr<player>>> SceneGraph::operator_U_2eGetPresentableToPlayers_U(TNonNullPtr<entity> Entity)
	{
		if (presentation_component* PresentationComponent = Entity->GetComponentByType<presentation_component>())
		{
			return PresentationComponent->GetPresentableTo();
		}
		return {};
	}

	PRESENTATION_COMPONENT_IMPL()

	void presentation_component::OnBeginSimulation()
	{
		using namespace UE::Net;

		Super::OnBeginSimulation();
		UWorld* World = Entity->GetWorld();
		if (!World)
		{
			return;
		}

		// Disable the component if the entity is not even replicated
		if (replication_component* ReplicationComponent = Entity->GetComponentByType<replication_component>())
		{
			if (ReplicationComponent->IsReplicationEnabled() == false)
			{
				bDisabled = true;
				return;
			}
		}

		// Fully stable entities are loaded by the client independently of replication, so an exclusion filter cannot hide them.
		if (Entity->IsFullNameStableForNetworking())
		{
			ensureMsgf(false, TEXT("The presentation_component is not supported on fully stable entities. SetPresentableToPlayers should not be called on entity: %s"), *GetPathNameSafe(Entity));

			bDisabled = true;
			return;
		}

		FReplicationSystemUtil::ForEachServerSystemAndBridge(World, [&](UReplicationSystem* ReplicationSystem, UEngineReplicationBridge* Bridge)
		{
			// Entity object names are not unique, so let Iris generate a unique group name (FORT-1098760).
			const FNetObjectGroupHandle GroupHandle = ReplicationSystem->CreateGroup(NAME_None);
			if (!GroupHandle.IsValid())
			{
				UE_LOGF(LogPresentationComponent, Error, "Failed to create an exclusion filter group for entity %ls. SetPresentableToPlayers will have no effect on it.", *GetPathNameSafe(Entity));
				return;
			}
			ExclusionGroupHandle = GroupHandle;

			ReplicationSystem->AddExclusionFilterGroup(ExclusionGroupHandle);

			FNetRefHandle RefHandle = Bridge->GetReplicatedRefHandle(Entity);
			if (ensureMsgf(RefHandle.IsValid(), TEXT("Entity %s doesn't have a valid handle. The presentation filtering won't work."), *GetPathNameSafe(Entity)))
			{
				ReplicationSystem->AddToGroup(ExclusionGroupHandle, RefHandle);

				// Replicate for clients that are already in the presentable list.
				if (PresentableTo.Get().Num())
				{
					for (const TNonNullPtr<player>& Player : PresentableTo.Get())
					{
						if (APlayerController* ThisController = Player->GetPlayerController())
						{
							const UNetConnection* PlayerNetConnection = ThisController->GetNetConnection();
							FConnectionHandle PlayerConnectionHandle = PlayerNetConnection ? PlayerNetConnection->GetConnectionHandle() : FConnectionHandle();

							if (PlayerConnectionHandle.IsValid())
							{
								ReplicationSystem->SetGroupFilterStatus(ExclusionGroupHandle, PlayerConnectionHandle.GetParentConnectionId(), ENetFilterStatus::Allow);
							}
						}
					}
				}
			}
		});
	}

	void presentation_component::OnEndSimulation()
	{
		using namespace UE::Net;

		Super::OnEndSimulation();

		UWorld* World = Entity->GetWorld();
		if (!World)
		{
			return;
		}

		if (bDisabled || !ExclusionGroupHandle.IsValid())
		{
			return;
		}

		FReplicationSystemUtil::ForEachServerSystemAndBridge(World, [&](UReplicationSystem* ReplicationSystem, UEngineReplicationBridge* Bridge)
		{
			FNetRefHandle RefHandle = Bridge->GetReplicatedRefHandle(Entity);
			if (RefHandle.IsValid())
			{
				ReplicationSystem->RemoveFromGroup(ExclusionGroupHandle, RefHandle);
			}

			ReplicationSystem->DestroyGroup(ExclusionGroupHandle);
		});

		ExclusionGroupHandle = FNetObjectGroupHandle();
	}
	

	void presentation_component::SetPresentableTo(const TArray<TNonNullPtr<verse::player>>& NewPresentableTo)
	{
		if (bDisabled)
		{
			return;
		}

		// Duplicate the new array so we can modify it
		TArray<TNonNullPtr<verse::player>> NewPresentableToArr = TArray<TNonNullPtr<verse::player>>(NewPresentableTo);

		// Remove duplicates from the new array
		Algo::Sort(NewPresentableToArr);
		NewPresentableToArr.SetNumUninitialized(Algo::Unique(NewPresentableToArr));

		// Populate a list of added players and a list of removed players
		const int32 PreAllocateNum = FMath::Max(PresentableTo.Get().Num(), NewPresentableTo.Num());
		TArray<TNonNullPtr<verse::player>> RemovedPlayers;
		TArray<TNonNullPtr<verse::player>> AddedPlayers;
		RemovedPlayers.Reserve(PreAllocateNum);
		AddedPlayers.Reserve(PreAllocateNum);

		for (const TNonNullPtr<verse::player> NewPlayer : NewPresentableToArr)
		{
			if (!PresentableTo.Get().Contains(NewPlayer))
			{
				AddedPlayers.Add(NewPlayer);
			}
		}

		for (const TNonNullPtr<verse::player> CurrentPlayer : PresentableTo.Get())
		{
			if (!NewPresentableToArr.Contains(CurrentPlayer))
			{
				RemovedPlayers.Add(CurrentPlayer);
			}
		}

		// Update the presentation array with the new players
		PresentableTo.Set(NewPresentableToArr, this);

		// Apply the appropriate network filtering for added and removed players
		if (AddedPlayers.Num())
		{
			for (const TNonNullPtr<verse::player> AddedPlayer : AddedPlayers)
			{
				PresentableToAdded(AddedPlayer);
			}
		}

		if (RemovedPlayers.Num())
		{
			for (const TNonNullPtr<verse::player> RemovedPlayer : RemovedPlayers)
			{
				PresentableToRemoved(RemovedPlayer);
			}
		}

	}

	void presentation_component::PresentableToAdded(const TNonNullPtr<player> Player)
	{
		using namespace UE::Net;

		if (bDisabled || !ExclusionGroupHandle.IsValid())
		{
			return;
		}

		if (APlayerController* Controller = Player->GetPlayerController())
		{
			UWorld* World = Entity->GetWorld();
			FReplicationSystemUtil::ForEachServerSystem(World, [&](UReplicationSystem* ReplicationSystem)
			{
				const UNetConnection* PlayerNetConnection = Controller->GetNetConnection();
				FConnectionHandle PlayerConnectionHandle = PlayerNetConnection ? PlayerNetConnection->GetConnectionHandle() : FConnectionHandle();

				if (PlayerConnectionHandle.IsValid())
				{
					ReplicationSystem->SetGroupFilterStatus(ExclusionGroupHandle, PlayerConnectionHandle.GetParentConnectionId(), ENetFilterStatus::Allow);
				}
			});
		}
	}

	void presentation_component::PresentableToRemoved(const TNonNullPtr<player> Player)
	{
		using namespace UE::Net;

		if (bDisabled || !ExclusionGroupHandle.IsValid())
		{
			return;
		}

		if (APlayerController* Controller = Player->GetPlayerController())
		{
			UWorld* World = Entity->GetWorld();

			// Stop replication for this client
			FReplicationSystemUtil::ForEachServerSystem(World, [&](UReplicationSystem* ReplicationSystem)
			{

				const UNetConnection* PlayerNetConnection = Controller->GetNetConnection();
				FConnectionHandle PlayerConnectionHandle = PlayerNetConnection ? PlayerNetConnection->GetConnectionHandle() : FConnectionHandle();

				if (PlayerConnectionHandle.IsValid())
				{
					ReplicationSystem->SetGroupFilterStatus(ExclusionGroupHandle, PlayerConnectionHandle.GetParentConnectionId(), ENetFilterStatus::Disallow);
				}
			});
		}
	}

	bool presentation_component::LocalIsPresentableTo(verse::player* Player) const
	{
		if (!Player)
		{
			return false;
		}

		if (bDisabled)
		{
			// Always return true since the filtering is disabled
			return true;
		}

		// check if this player can be presented to.
		return PresentableTo.Get().Contains(Player);
	}
}