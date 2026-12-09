// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerPrimitiveDataEntityComponent.h"

#include "MeshEntityComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerState.h"
#include "EntityReplicationUtil.h"
#include "Player/VersePlayerPrimitiveDataContext.h"
#include "VerseEvent.h"
#include "VersePredicts.h"

#include "SceneGraph.player_primitive_data_component.gen.ipp"

namespace verse {
	// ----------------------------------------------------------------
	//	player_primitive_data_component
	// ----------------------------------------------------------------

	PLAYER_PRIMITIVE_DATA_COMPONENT_IMPL()
	
	void player_primitive_data_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		// Reserve the custom primitive data slots before the entity enters the scene: a non-empty store is the generic signal
		// the mesh implementations use to keep this mesh on a per-primitive render path (an ISM group cannot vary the data per entity).
		// The compute pass sizes the store to the real payload later; zeroed slots render the material's defaults until then.
		constexpr int32 NumReservedPrimitiveDataSlots = 4;
		verse::entity* OwnerEntity = GetEntity();
		verse::mesh_component* MeshComp = OwnerEntity ? OwnerEntity->GetComponentByType<verse::mesh_component>() : nullptr;
		FCustomPrimitiveData* Target = MeshComp ? MeshComp->GetCustomPrimitiveDataForWrite() : nullptr;
		if (Target && Target->Data.IsEmpty())
		{
			Target->Data.SetNumZeroed(NumReservedPrimitiveDataSlots);
		}
	}

	void player_primitive_data_component::OnBeginSimulation()
	{
		Super::OnBeginSimulation();
	
		if (UE::Net::EntityReplicationUtil::IsServerWorld(Entity))
		{
			// Replicate "this" to predicts clients, but only once ComputePlayerPrimitiveDataEvent has a <predicts> subscriber.
			VersePredicts().ServerAddEventTriggers(Entity->GetWorld(), this, { ComputePlayerPrimitiveDataEvent.Get().GetObject() });
		}
	}
	
	void player_primitive_data_component::OnPredictsClientSetObjectID()
	{
		Super::OnPredictsClientSetObjectID();
	
		// Register a delegate to get notified when something subscribes to PlayerPrimitiveDataTransportEvent on the server.
		// We can then react by triggering ComputePlayerPrimitiveDataEvent and passing the replicated self-object (the user data)
		// that got subscribed to PlayerPrimitiveDataTransportEvent.
		if (!OnPredictsFuncRegisteredHandle.IsValid())
		{
			subscribable_event_intrnl* Transport = PlayerPrimitiveDataTransportEvent.Get();
			OnPredictsFuncRegisteredHandle = VersePredicts().ClientAddPredictsFuncRegistrationListener(Transport, FClientOnPredictsFuncRegistered::CreateUObject(this, &player_primitive_data_component::OnPredictsFuncRegistered));
		}
	}
	
	void player_primitive_data_component::OnPredictsFuncRegistered(const FPredictsFuncRegistration& Reg)
	{
		verse::player_primitive_data_payload* UserData = Cast<verse::player_primitive_data_payload>(Reg.SelfObject);
		if (!UserData)
		{
			return;
		}
		RecomputePlayerPrimitiveData(TNonNullPtr<verse::player_primitive_data_payload>(UserData));
	}
	
	void player_primitive_data_component::RecomputePlayerPrimitiveData(TNonNullPtr<verse::player_primitive_data_payload> UserData)
	{
		UWorld* World = GetWorld();
		if (!World)
		{
			return;
		}
	
		// No local players on a dedicated server.
		if (UE::Net::EntityReplicationUtil::IsServerWorld(World))
		{
			return;
		}
	
		verse::entity* OwnerEntity = GetEntity();
		if (!OwnerEntity)
		{
			return;
		}
	
		// Custom primitive data lives on the sibling mesh_component. Nothing to write to without one.
		verse::mesh_component* MeshComp = OwnerEntity->GetComponentByType<verse::mesh_component>();
		if (!MeshComp)
		{
			return;
		}
	
		FCustomPrimitiveData* Target = MeshComp->GetCustomPrimitiveDataForWrite();
		if (!Target)
		{
			return;
		}
	
		subscribable_event_intrnl* ComputeEvent = Cast<subscribable_event_intrnl>(ComputePlayerPrimitiveDataEvent.Get().GetObject().Get());
		if (!ComputeEvent)
		{
			return;
		}
	
		TArray<verse::player*, TInlineAllocator<4>> LocalVersePlayers;
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			for (ULocalPlayer* LocalPlayer : GameInstance->GetLocalPlayers())
			{
				if (APlayerController* PlayerController = LocalPlayer->GetPlayerController(World))
				{
					if (PlayerController->PlayerState)
					{
						const FUniqueNetIdRepl& UniqueId = PlayerController->PlayerState->GetUniqueId();
						if (verse::player* Player = verse::player::GetPlayerForNetId(World, UniqueId))
						{
							LocalVersePlayers.Add(Player);
						}
					}
				}
			}
		}
	
		if (LocalVersePlayers.IsEmpty())
		{
			return;
		}
	
		bool bAnyWrite = false;
		for (verse::player* Player : LocalVersePlayers)
		{
			TStrongObjectPtr<verse::player_primitive_data_context> Ctx(NewObject<verse::player_primitive_data_context>());
			Ctx->Player.Init(Player, Ctx.Get());
			Ctx->Entity.Init(OwnerEntity, Ctx.Get());
			Ctx->UserData.Init(UserData, Ctx.Get());
	
			// Point the context at the mesh's live buffer. Untouched slots persist across invalidations.
			Ctx->Target = Target;
	
			ComputeEvent->Signal(FVerseValue(TNonNullPtr<verse::player_primitive_data_context>(Ctx.Get())));
	
			// Clear the target so a stashed context can't write into the mesh after this Signal returns.
			Ctx->Target = nullptr;
			bAnyWrite |= Ctx->bDirty;
		}
	
		if (bAnyWrite)
		{
			MeshComp->FlushCustomPrimitiveDataToScene();
		}
	}

} // verse
