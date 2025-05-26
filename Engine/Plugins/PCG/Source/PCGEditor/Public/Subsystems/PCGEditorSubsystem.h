// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "EditorSubsystem.h"
#include "TickableEditorObject.h"

#include "Subsystems/IPCGBaseSubsystem.h"

#include "PCGEditorSubsystem.generated.h"

UCLASS(MinimalAPI)
class UPCGEditorSubsystem : public UEditorSubsystem, public IPCGBaseSubsystem, public FTickableEditorObject
{
	GENERATED_BODY()

	PCGEDITOR_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	PCGEDITOR_API virtual void Deinitialize() override;

protected:
	//** FTickableEditorObject Interface
	PCGEDITOR_API virtual void Tick(float DeltaTime) override;
	PCGEDITOR_API virtual ETickableTickType GetTickableTickType() const override ;
	PCGEDITOR_API virtual TStatId GetStatId() const override;
	//~ END FTickableEditorObject Interface
};

#endif // WITH_EDITOR