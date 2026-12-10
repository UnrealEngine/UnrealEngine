// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAndNavEditorProvidersImpl.h"
#include "ShowFlags/DebugShowFlags.h"

#include "Editor.h"
#include "EditorSupportDelegates.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "LevelEditorViewport.h"
#include "PackageSourceControlHelper.h"
#include "ActorFactories/ActorFactory.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "HitProxies.h"
#include "TimerManager.h"

#include "ISMPool/ISMPoolEditorInterface.h"
#include "NavigationSystemEditorInterface.h"
#include "NavMesh/NavMeshBoundsVolume.h"

class FISMPoolEditorProvider : public IISMPoolEditorProvider
{
public:
	virtual UInstancedStaticMeshComponent* GetEditorHoveredISMComponent() const override
	{
		if (GCurrentLevelEditingViewportClient)
		{
			FViewport* Viewport = GCurrentLevelEditingViewportClient->Viewport;
			HHitProxy* HitResult = Viewport->GetHitProxy(Viewport->GetMouseX(), Viewport->GetMouseY());
			if (HActor* HitActor = HitProxyCast<HActor>(HitResult))
			{
				return const_cast<UInstancedStaticMeshComponent*>(Cast<UInstancedStaticMeshComponent>(HitActor->PrimComponent));
			}
		}
		return nullptr;
	}

	virtual AActor* GetEditorWorldCounterpartActor(AActor* Actor) const override
	{
		return EditorUtilities::GetEditorWorldCounterpartActor(Actor);
	}
};

class FNavigationSystemEditorProvider : public INavigationSystemEditorProvider
{
public:
	virtual FTimerManager* GetEditorTimerManager() const override
	{
		return GEditor ? &GEditor->GetTimerManager().Get() : nullptr;
	}

	virtual bool AreAnyEditorViewportsVisible() const override
	{
		if (GEditor)
		{
			for (FEditorViewportClient* CurrentViewport : GEditor->GetAllViewportClients())
			{
				if (CurrentViewport && CurrentViewport->IsVisible())
				{
					return true;
				}
			}
		}
		return false;
	}

	virtual bool IsNavigationShowFlagSetOnAnyEditorViewport() const override
	{
		if (GEditor)
		{
			for (FEditorViewportClient* CurrentViewport : GEditor->GetAllViewportClients())
			{
				if (CurrentViewport && CurrentViewport->EngineShowFlags.As<FDebugShowFlags>().Navigation)
				{
					return true;
				}
			}
		}
		return false;
	}

	virtual void RedrawAllEditorViewports() const override
	{
		FEditorSupportDelegates::RedrawAllViewports.Broadcast();
	}

	virtual void ConfigureNavMeshBoundsActorFactories() const override
	{
		if (GEditor)
		{
			for (UActorFactory* Factory : GEditor->ActorFactories)
			{
				// For ANavMeshBoundsVolume, do not use placement extent so that the volume embeds into the surface.
				// When flush with the surface, the collision might not be in the volume and the navmesh might not generate.
				const TSubclassOf<AActor> ActorClass = Factory->NewActorClass;
				if (ActorClass != nullptr && ActorClass->IsChildOf(ANavMeshBoundsVolume::StaticClass()))
				{
					Factory->bUsePlacementExtent = false;
				}
			}
		}
	}

	virtual bool DeletePackageWithSourceControl(UPackage* Package) const override
	{
		FPackageSourceControlHelper PackageHelper;
		if (PackageHelper.UseSourceControl())
		{
			return PackageHelper.Delete(Package);
		}
		return false;
	}
};

static FISMPoolEditorProvider GISMPoolEditorProviderInstance;
static FNavigationSystemEditorProvider GNavigationSystemEditorProviderInstance;
static FDelegateHandle GNavSysOnMapOpenedHandle;

void RegisterPhysicsAndNavEditorProviders()
{
	SetISMPoolEditorProvider(&GISMPoolEditorProviderInstance);
	SetNavigationSystemEditorProvider(&GNavigationSystemEditorProviderInstance);

	GNavSysOnMapOpenedHandle = FEditorDelegates::OnMapOpened.AddStatic(
		[](const FString& Filename, bool bAsTemplate)
		{
			NavSysOnEditorMapOpened().Broadcast(Filename, bAsTemplate);
		});
}

void UnregisterPhysicsAndNavEditorProviders()
{
	FEditorDelegates::OnMapOpened.Remove(GNavSysOnMapOpenedHandle);
	GNavSysOnMapOpenedHandle.Reset();

	SetISMPoolEditorProvider(nullptr);
	SetNavigationSystemEditorProvider(nullptr);
}
