// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "MoviePipelineGameMode.generated.h"

UCLASS(MinimalAPI)
class AMoviePipelineGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	MOVIERENDERPIPELINECORE_API virtual void BeginPlay() override;
};
