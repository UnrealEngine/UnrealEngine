// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoStreamingModule.h"
#include "FastGeoPrimitiveComponent.h"
#include "FastGeoStaticMeshComponent.h"
#include "FastGeoInstancedStaticMeshComponent.h"
#include "FastGeoWorldSubsystem.h"
#include "Modules/ModuleManager.h"
#include "Engine/World.h"

IMPLEMENT_MODULE(FFastGeoStreamingModule, FastGeoStreaming);

void FFastGeoStreamingModule::StartupModule()
{
	IPrimitiveComponent::AddImplementer(FComponentInterfaceImplementation(UFastGeoContainer::StaticClass(),  [](UObject* Obj)
	{
		return CastChecked<UFastGeoContainer>(Obj)->GetPrimitiveComponents();
	}));

	IStaticMeshComponent::AddImplementer(FComponentInterfaceImplementation(UFastGeoContainer::StaticClass(),  [](UObject* Obj)
	{
		return CastChecked<UFastGeoContainer>(Obj)->GetStaticMeshComponents();
	}));

	Handle_OnWorldPreSendAllEndOfFrameUpdates = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddRaw(this, &FFastGeoStreamingModule::OnWorldPreSendAllEndOfFrameUpdates);
}

void FFastGeoStreamingModule::ShutdownModule()
{
	IPrimitiveComponent::RemoveImplementer(UFastGeoContainer::StaticClass());
	IStaticMeshComponent::RemoveImplementer(UFastGeoContainer::StaticClass());

	FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(Handle_OnWorldPreSendAllEndOfFrameUpdates);
}

void FFastGeoStreamingModule::OnWorldPreSendAllEndOfFrameUpdates(UWorld* InWorld)
{
	if (UFastGeoWorldSubsystem* WorldSubsystem = InWorld->GetSubsystem<UFastGeoWorldSubsystem>())
	{
		WorldSubsystem->ProcessPendingRecreate();
	}
}
