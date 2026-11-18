// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "UObject/ObjectPtr.h"

#include "NiagaraEditApiSubsystem.generated.h"

class UNiagaraEditApiCompilation;
class UNiagaraEditApiLightweight;
class UNiagaraEditApiParameterBindings;
class UNiagaraEditApiRenderers;
class UNiagaraEditApiSimulationStages;

/**
 * Entry point for scripting Niagara assets. Each area of the API is a property of its own, such as parameter_bindings.
 * Work in progress while authoring migrates from the Niagara toolsets: prefer the toolsets (NiagaraToolset_System and
 * related) for now, and use this API only where they have no equivalent.
 */
UCLASS()
class UNiagaraEditApiSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiCompilation> Compilation;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiLightweight> Lightweight;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiParameterBindings> ParameterBindings;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiRenderers> Renderers;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiSimulationStages> SimulationStages;
};
