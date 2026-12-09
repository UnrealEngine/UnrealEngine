// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StaticMeshComponentBridge.h"
#include "Assets/AssetTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Entity.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"

void FStaticMeshComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	ActorStaticMeshComponent = Cast<UStaticMeshComponent>(InObject);
	EntityStaticMeshComponent = InEntity->GetComponentByType<verse::mesh_component>();
	Entity = InEntity;
}

void FStaticMeshComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(Entity.IsValid() && ActorStaticMeshComponent.IsValid()))
	{
		OnActorComponentStaticMeshChanged();

		// Static mesh components do not have runtime events for changing material or mesh and adding them would be have memory implications
		// However, when these values change the component does have its render state marked dirty so listen for that and scan for changes then instead
		ActorStaticMeshComponent->MarkRenderStateDirtyEvent.AddSP(this, &FStaticMeshComponentBridge::OnActorComponentRenderStateDirty);
	}
}

void FStaticMeshComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (EntityStaticMeshComponent.IsValid())
	{
		EntityStaticMeshComponent->GetOnMaterialChangedDelegate().RemoveAll(this);
	}

	if (ActorStaticMeshComponent.IsValid())
	{
		ActorStaticMeshComponent->MarkRenderStateDirtyEvent.RemoveAll(this);
	}
}

void FStaticMeshComponentBridge::OnEntityComponentMaterialChanged(verse::mesh_component& InEntityStaticMeshComponent)
{
	if (ActorStaticMeshComponent.IsValid())
	{
		TArray<TObjectPtr<UMaterialInterface>> Materials;
		InEntityStaticMeshComponent.GetUEMaterials(Materials);
		for (int32 Index = 0; Index < Materials.Num(); Index++)
		{
			if(Materials[Index])
			{
				ActorStaticMeshComponent->SetMaterial(Index, Materials[Index]);
			}
		}
	}
}

void FStaticMeshComponentBridge::OnActorComponentRenderStateDirty(UActorComponent& ActorComponent)
{
	// Disabling automatic conversion from unreal assets to verse assets while we decide how we want to handle that for interop.
	/*
	if (EntityStaticMeshComponent.IsValid() && ActorStaticMeshComponent.IsValid())
	{
		const UStaticMesh* ActorComponentMesh = ActorStaticMeshComponent->GetStaticMesh();
		if (ActorComponentMesh != EntityStaticMeshComponent->GetStaticMesh())
		{
			OnActorComponentStaticMeshChanged();
		}

		const UMaterialInterface* ActorComponentMaterial = ActorStaticMeshComponent->GetMaterial(0);
		if (ActorComponentMaterial != EntityStaticMeshComponent->GetMaterial())
		{
			OnActorComponentMaterialChanged(ActorComponentMaterial);
		}
	}
	*/
}

void FStaticMeshComponentBridge::OnActorComponentStaticMeshChanged()
{
	BRIDGE_GUARD(FName("StaticMesh"))

	if (EntityStaticMeshComponent.IsValid())
	{
		EntityStaticMeshComponent->GetOnMaterialChangedDelegate().RemoveAll(this);
		EntityStaticMeshComponent->RemoveFromEntity();
		EntityStaticMeshComponent = nullptr;
	}

	const UStaticMesh* ChangedMesh = ActorStaticMeshComponent->GetStaticMesh();
	if (ChangedMesh && Entity.IsValid())
	{
		EntityStaticMeshComponent = NewObject<verse::mesh_component>(Entity.Get(), NAME_None, RF_Transactional);
		TNonNullPtr<verse::mesh> NewMesh = NewObject<verse::mesh>(EntityStaticMeshComponent.Get(), NAME_None, RF_Transactional);
		NewMesh->SetAssetPath(ChangedMesh->GetPathName());

		
		EntityStaticMeshComponent->SetWantsImplementation(false);
		EntityStaticMeshComponent->Mesh.Init(NewMesh, EntityStaticMeshComponent.Get());

		Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ EntityStaticMeshComponent.Get() }));

		const int32 NumMaterials = ActorStaticMeshComponent->GetNumMaterials();
		for (int32 Index = 0; Index < NumMaterials; Index++)
		{
			OnActorComponentMaterialChanged(ActorStaticMeshComponent->GetMaterial(Index), Index);
		}

		EntityStaticMeshComponent->GetOnMaterialChangedDelegate().AddSP(this, &FStaticMeshComponentBridge::OnEntityComponentMaterialChanged);

	}
}

void FStaticMeshComponentBridge::OnActorComponentMaterialChanged(const UMaterialInterface* ChangedMaterial, const int64 SlotIndex)
{
	BRIDGE_GUARD(FName("Material"))

	if (EntityStaticMeshComponent.IsValid())
	{
		if (ChangedMaterial)
		{
			verse::material* NewMaterial = NewObject<verse::material>(EntityStaticMeshComponent.Get(), NAME_None, RF_Transactional);
			NewMaterial->SetAssetPath(ChangedMaterial->GetPathName());

			EntityStaticMeshComponent->SetMaterial(NewMaterial, SlotIndex);
		}
	}
}
