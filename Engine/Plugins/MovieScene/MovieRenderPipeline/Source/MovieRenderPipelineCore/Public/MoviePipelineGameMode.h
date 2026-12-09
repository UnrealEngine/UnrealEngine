// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
