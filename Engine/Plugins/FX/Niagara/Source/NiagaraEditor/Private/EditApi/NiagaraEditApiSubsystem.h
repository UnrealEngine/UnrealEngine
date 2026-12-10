// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorSubsystem.h"
#include "UObject/ObjectPtr.h"

#include "NiagaraEditApiSubsystem.generated.h"

class UNiagaraEditApiAssets;
class UNiagaraEditApiCodeModules;
class UNiagaraEditApiCompilation;
class UNiagaraEditApiEmitters;
class UNiagaraEditApiEventHandlers;
class UNiagaraEditApiLightweight;
class UNiagaraEditApiLiterals;
class UNiagaraEditApiParameterBindings;
class UNiagaraEditApiRenderers;
class UNiagaraEditApiScripts;
class UNiagaraEditApiSimulationStages;
class UNiagaraEditApiSystems;
class UNiagaraEditApiStacks;
class UNiagaraEditApiUserParameters;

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
	TObjectPtr<UNiagaraEditApiAssets> Assets;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiCodeModules> CodeModules;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiCompilation> Compilation;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiEmitters> Emitters;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiEventHandlers> EventHandlers;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiLightweight> Lightweight;

	/** Makes the typed values other areas take, such as parameter_bindings.set_constant. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiLiterals> Literals;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiParameterBindings> ParameterBindings;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiRenderers> Renderers;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiScripts> Scripts;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiSimulationStages> SimulationStages;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiSystems> Systems;

	/** Reads module stacks and adds, enables and removes their modules. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiStacks> Stacks;

	/** Inspects and edits User parameter definitions and defaults on system assets. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraEditApiUserParameters> UserParameters;
};
