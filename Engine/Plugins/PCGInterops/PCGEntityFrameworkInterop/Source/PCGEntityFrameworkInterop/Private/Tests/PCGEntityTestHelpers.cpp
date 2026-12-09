// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/PCGEntityTestHelpers.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "Templates/NonNullPointer.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"

namespace PCGEntityTestHelpers
{
	UWorld* CreateTestWorld(EWorldType::Type WorldType)
	{
		FWorldContext& WorldContext = GEngine->CreateNewWorldContext(WorldType);
		UWorld* World = UWorld::CreateWorld(WorldType, /*bInformEngineOfWorld=*/false);
		WorldContext.SetCurrentWorld(World);
		return World;
	}

	void DestroyTestWorld(UWorld*& InOutWorld)
	{
		if (InOutWorld == nullptr)
		{
			return;
		}

		InOutWorld->DestroyWorld(/*bInformEngineOfWorld=*/false);
		GEngine->DestroyWorldContext(InOutWorld);
		InOutWorld = nullptr;
	}

	UPCGComponent* CreateExecutionSource(UWorld& World)
	{
		AActor* Actor = World.SpawnActor<AActor>();
		// Keeps the component out of the world's PCG subsystem, which would refresh it on its own and requires bounds
		// this bare actor does not have; the tests execute the node directly.
		Actor->bIsEditorPreviewActor = true;
		USceneComponent* RootComponent = NewObject<USceneComponent>(Actor, FName("DefaultSceneRoot"), RF_Transient);
		Actor->SetRootComponent(RootComponent);
		Actor->AddInstanceComponent(RootComponent);
		RootComponent->RegisterComponent();

		UPCGComponent* PCGComponent = NewObject<UPCGComponent>(Actor, FName("Test PCG Component"), RF_Transient);
		Actor->AddInstanceComponent(PCGComponent);
		PCGComponent->RegisterComponent();
		PCGComponent->SetIsPartitioned(false);
		PCGComponent->SetGraphLocal(NewObject<UPCGGraph>(PCGComponent, FName("Test PCG Graph"), RF_Transient));
		return PCGComponent;
	}

	EOverriddenPropertyOperation OwnedEntityOverrideOperation(verse::entity* Owner, verse::entity* Child)
	{
		FProperty* OwnedEntitiesProperty = UBaseEntity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
		if (OwnedEntitiesProperty == nullptr)
		{
			return EOverriddenPropertyOperation::None;
		}

		// GetEntities returns by value: keep the array itself alive rather than viewing the temporary.
		TArray<TNonNullPtr<verse::entity>> Owned = Owner->GetEntities();
		for (int32 Index = 0; Index < Owned.Num(); ++Index)
		{
			if (Owned[Index].Get() != Child)
			{
				continue;
			}
			FPropertyVisitorPath PropertyPath((FPropertyVisitorInfo(OwnedEntitiesProperty)));
			PropertyPath.Top().Index = Index;
			PropertyPath.Top().PropertyInfo = EPropertyVisitorInfoType::ContainerIndex;
			return FOverridableManager::Get().GetOverriddenPropertyOperation(Owner, PropertyPath);
		}
		return EOverriddenPropertyOperation::None;
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
