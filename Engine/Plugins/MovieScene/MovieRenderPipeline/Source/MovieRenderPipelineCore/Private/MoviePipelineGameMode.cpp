// Copyright Epic Games, Inc. All Rights Reserved.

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
