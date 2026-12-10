// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MoviePipelineGameMode.h"
#include "GameFramework/PlayerController.h"

void AMoviePipelineGameMode::BeginPlay()
{
	APlayerController* PlayerController = UGameplayStatics::GetPlayerController(this, 0);
	if(PlayerController)
	{
		const bool bCinematicMode = true;
		const bool bHidePlayer = true;
		const bool bHideHUD = true;
		const bool bPreventMovement = true;
		const bool bPreventTurning = true;
		PlayerController->SetCinematicMode(bCinematicMode, bHidePlayer, bHideHUD, bPreventMovement, bPreventTurning);
	}
}
