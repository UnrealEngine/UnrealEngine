// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataConsoleVariableAssetListener.h"
#include "Subsystems/EngineSubsystem.h"
#include "DataDrivenConsoleVariablesRuntimeSubsystem.generated.h"

// Registers data-driven CVars at game startup, and as Game Feature Plugins mount and unmount content afterwards.
// Only active in non-editor builds.
UCLASS()
class DATADRIVENCONSOLEVARIABLES_API UDataDrivenConsoleVariablesRuntimeSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem interface

private:
	FDataConsoleVariableAssetListener AssetListener;
};
