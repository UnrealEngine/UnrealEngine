// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/GameModeBase.h"

#include "EditorAppToolsetTestFixtures.generated.h"

/** Forces a player login failure during PIE to exercise the startup error path. */
UCLASS(Hidden, HideDropdown, NotBlueprintable, NotBlueprintType)
class AEditorAppToolsetSpawnFailureGameMode : public AGameModeBase
{
	GENERATED_BODY()

protected:
	virtual AActor* FindPlayerStart_Implementation(AController* Player, const FString& IncomingName) override
	{
		return nullptr;
	}
};
