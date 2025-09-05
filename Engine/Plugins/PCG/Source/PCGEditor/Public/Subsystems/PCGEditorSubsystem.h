// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "TickableEditorObject.h"

#include "Subsystems/IPCGBaseSubsystem.h"

#include "PCGEditorSubsystem.generated.h"

struct FPCGEditorDefaultExecutionSourceParams;
class UPCGEditorDefaultExecutionSource;

UCLASS(MinimalAPI)
class UPCGEditorSubsystem : public UEditorSubsystem, public IPCGBaseSubsystem, public FTickableEditorObject
{
	GENERATED_BODY()
	
public:
	PCGEDITOR_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	PCGEDITOR_API virtual void Deinitialize() override;

	PCGEDITOR_API UPCGEditorDefaultExecutionSource* CreateEditorExecutionSource(const FPCGEditorDefaultExecutionSourceParams& InParams);

	PCGEDITOR_API void GenerateGraph(const FPCGEditorDefaultExecutionSourceParams& InParams);

	PCGEDITOR_API virtual void NotifyGraphChanged(UPCGGraph* InGraph, EPCGChangeType ChangeType) override;

	PCGEDITOR_API virtual void OnPCGSourceGenerationDone(IPCGGraphExecutionSource* InExecutionSource, EPCGGenerationStatus InStatus) override;
protected:
	//** FTickableEditorObject Interface
	PCGEDITOR_API virtual void Tick(float DeltaTime) override;
	PCGEDITOR_API virtual ETickableTickType GetTickableTickType() const override ;
	PCGEDITOR_API virtual TStatId GetStatId() const override;
	//~ END FTickableEditorObject Interface

	UPROPERTY()
	TArray<TObjectPtr<UPCGEditorDefaultExecutionSource>> ExecutionSources;
};