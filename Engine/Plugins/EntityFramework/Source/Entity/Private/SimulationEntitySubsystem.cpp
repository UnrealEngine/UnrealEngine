// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SimulationEntitySubsystem.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "SimulationEntity.h"

#include "Engine/NetDriver.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"

static bool bDestroySimulationEntityActorOnWorldCleanup = true;
static FAutoConsoleVariableRef CVarRollbackDestroySimulationEntityActorOnWorldCleanup(
	TEXT("SceneGraph.DestroySimulationEntityActorOnWorldCleanup"), bDestroySimulationEntityActorOnWorldCleanup,
	TEXT("When world cleanup deinitializes USimulationEntitySubsystem, rename and destroy its simulation entity actor"));

bool USimulationEntitySubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game
		|| WorldType == EWorldType::PIE
		|| WorldType == EWorldType::Editor
		|| WorldType == EWorldType::EditorPreview
		|| WorldType == EWorldType::GamePreview;
}

void USimulationEntitySubsystem::PostInitialize()
{
	Super::PostInitialize();

	GetOrCreateSimulationEntityActor();

	StartReplicatingWorldHandle = UE::Net::FReplicationSystemUtil::OnWorldStartedReplicating.AddUObject(this, &USimulationEntitySubsystem::OnStartReplicatingWorldForNetDriver);

	StopReplicatingWorldHandle = UE::Net::FReplicationSystemUtil::OnWorldStoppedReplicating.AddUObject(this, &USimulationEntitySubsystem::OnStopReplicatingWorldForNetDriver);
}

void USimulationEntitySubsystem::OnStartReplicatingWorldForNetDriver(UWorld* World, UNetDriver* NetDriver)
{
	if (World != GetWorld() || !NetDriver || NetDriver->NetDriverName != NAME_GameNetDriver)
	{
		return;
	}

	if (SimulationEntityActor)
	{
		SimulationEntityActor->StartReplicationForSimulatingEntities();
	}
}

void USimulationEntitySubsystem::OnStopReplicatingWorldForNetDriver(UWorld* World, UNetDriver* NetDriver)
{
	if (World != GetWorld() || !NetDriver || NetDriver->NetDriverName != NAME_GameNetDriver)
	{
		return;
	}

	if (SimulationEntityActor)
	{
		SimulationEntityActor->StopReplicationForSimulatingEntities();
	}
}

ASimulationEntity* USimulationEntitySubsystem::GetOrCreateSimulationEntityActor()
{
	if (SimulationEntityActor)
	{
		return SimulationEntityActor;
	}

	UWorld* World = GetWorld();
	if (!World || !World->IsInitialized() || World->bIsTearingDown)
	{
		return nullptr;
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.Name = FName(FString::Format(TEXT("{0}_SimulationEntityActor"), { *World->GetName() }));
	SpawnParameters.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Required_ErrorAndReturnNull;
	SpawnParameters.ObjectFlags = RF_Transient;
#if WITH_EDITOR
	SpawnParameters.bHideFromSceneOutliner = true;
#endif

	SimulationEntityActor = World->SpawnActor<ASimulationEntity>(ASimulationEntity::StaticClass(), SpawnParameters);
	return SimulationEntityActor;
}

void USimulationEntitySubsystem::PreDeinitialize()
{
	Super::PreDeinitialize();

	UE::Net::FReplicationSystemUtil::OnWorldStartedReplicating.Remove(StartReplicatingWorldHandle);
	StartReplicatingWorldHandle.Reset();

	UE::Net::FReplicationSystemUtil::OnWorldStoppedReplicating.Remove(StopReplicatingWorldHandle);
	StopReplicatingWorldHandle.Reset();

	if (bDestroySimulationEntityActorOnWorldCleanup && SimulationEntityActor)
	{
		// The actor's name is deterministic (see GetOrCreateSimulationEntityActor) and must be free if this world is re-initialized before the next GC purge.
		const FName TrashName = MakeUniqueObjectName(SimulationEntityActor->GetOuter(), SimulationEntityActor->GetClass(),
			*FString::Printf(TEXT("TRASH_%s"), *SimulationEntityActor->GetName()));
		SimulationEntityActor->Rename(*TrashName.ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);

		SimulationEntityActor->Destroy();
		SimulationEntityActor = nullptr;
	}
}
