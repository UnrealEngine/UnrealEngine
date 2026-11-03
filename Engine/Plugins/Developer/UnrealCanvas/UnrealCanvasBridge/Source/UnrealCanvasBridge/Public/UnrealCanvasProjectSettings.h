// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "UnrealCanvasProjectSettings.generated.h"

/**
 * Project-wide Unreal Canvas settings, persisted to Config/DefaultEditor.ini and
 * checked into source control. Declares which Unreal Canvas project target
 * (<ProjectDir>/Config/<SharedFolderName>/<Target>/project.json) this UE project uses;
 * The server receives it as --project-config at launch.
 * Per-user override lives on UUnrealCanvasBridgeSettings (Editor Preferences).
 * Accessible via Edit > Project Settings > Plugins > Unreal Canvas Bridge.
 */
UCLASS(Config=Editor, defaultconfig, meta=(DisplayName="Unreal Canvas Bridge"))
class UNREALCANVASBRIDGE_API UUnrealCanvasProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	/**
	 * Folder name under <ProjectDir>/Config/<SharedFolderName>/ whose project.json is
	 * passed to the server as --project-config. Empty = no project default:
	 * the server launches in developer mode (all schemas, no approval gate)
	 * unless the per-user override on UUnrealCanvasBridgeSettings selects a target.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Project", meta=(DisplayName="Unreal Canvas Project Target"))
	FString ProjectTarget;
};
