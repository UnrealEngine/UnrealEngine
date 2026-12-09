// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MapReadyComponent.h"

#include "Engine/World.h"
#include "EntityVerseEngineSubsystem.h"
#include "SimulationEntity.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseStickyEvent.h"

#include "SceneGraph.map_ready_component.gen.ipp"

namespace verse
{
	MAP_READY_COMPONENT_IMPL()

	void map_ready_component::OnAddedToScene()
	{
		Super::OnAddedToScene();

		UWorld* World = GetWorld();
		if (!ensure(World))
		{
			return;
		}

		// This will trigger the MapReady event when the ActorsReady is signaled (If there are no other awaiting events)
		UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(GetEntity()) };
		AddDependency(verse::FExecutionContext::GetActiveContext(), ActorsReady);

		if (World->AreActorsInitialized() == false)
		{
			LoadingHandle = World->OnActorsInitialized.AddUObject(this, &map_ready_component::FinishedLoadingActors);
			return;
		}

		ActorsReady->Signal(FVerseValue{ FVerseValue::EConstruct::UninitializedValue });
	}

	void map_ready_component::OnRemovingFromScene()
	{
		if (LoadingHandle.IsValid())
		{
			UWorld* World = GetWorld();
			if (ensure(World))
			{
				World->OnActorsInitialized.Remove(LoadingHandle);
				LoadingHandle.Reset();
			}
		}

		Super::OnRemovingFromScene();
	}

	void map_ready_component::FinishedLoadingActors(const FActorsInitializedParams& InParams)
	{
		ActorsReady->Signal(FVerseValue{ FVerseValue::EConstruct::UninitializedValue });

		UWorld* World = GetWorld();
		if (ensure(World))
		{
			World->OnActorsInitialized.Remove(LoadingHandle);
			LoadingHandle.Reset();
		}
	}
}
