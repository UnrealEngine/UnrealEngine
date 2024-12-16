// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "AsyncMessageDeveloperSettings.generated.h"

UCLASS(Config=Game)
class UAsyncMessageDeveloperSettings final : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	
	bool GetShouldEnableWorldSubsystem() const;
	bool GetShouldEnableWorldSubsystemInEditor() const;

private:
	/**
	 * If true, then the async message world subsystem will be enabled.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Async Messages")
	bool bEnableWorldSubsystem = true;

	/**
	 * If true, then the async message subsystem will be created for editor worlds.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Async Messages")
	bool bEnableWorldSubsystemInEditor = false;
};