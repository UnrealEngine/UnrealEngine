// Copyright Epic Games, Inc. All Rights Reserved.

#include "SimulationEntitySubsystem.h"

#include "Engine/World.h"
#include "SimulationEntity.h"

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

	if (UWorld* World = GetWorld())
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.Name = FName(FString::Format(TEXT("{0}_SimulationEntityActor"), { *World->GetName() }));
		SpawnParameters.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Required_ErrorAndReturnNull;
		SpawnParameters.ObjectFlags = RF_Transient;
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
#endif

		SimulationEntityActor = World->SpawnActor<ASimulationEntity>(ASimulationEntity::StaticClass(), SpawnParameters);
	}
}
