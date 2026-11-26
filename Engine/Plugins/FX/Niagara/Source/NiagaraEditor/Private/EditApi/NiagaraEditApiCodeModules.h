// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditApi/NiagaraEditApiCompilationTypes.h"
#include "EditApi/NiagaraEditApiLiteral.h"
#include "EditApi/NiagaraEditApiTypes.h"
#include "UObject/Object.h"

#include "NiagaraEditApiCodeModules.generated.h"

class UNiagaraScript;
class UNiagaraSystem;

/** A value a code module reads or writes, and the identifier its code uses for it. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraCodeModuleParameter"))
struct FNiagaraApiCodeModuleParameter
{
	GENERATED_BODY()

	/**
	 * As an input, a Module namespace parameter is an input of the module in the stack, and any other namespace, such as Particles or Engine,
	 * is read where the module runs. As an output, it is written. Its type is a literal's, such as literals.make_vector2(...).type, or
	 * literals.make_data_interface(unreal.new_object(unreal.load_class(None, '/Script/Niagara.NiagaraDataInterfaceCurve'))).type.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	FNiagaraApiVariableDescriptor Variable;

	/** The identifier the code uses for it. None uses the last segment of the name, so Particles.Velocity is Velocity. */
	UPROPERTY(meta = (PythonReadWrite))
	FName CodeName;

	/** Module inputs only: the input's default, of its type. Left empty, the type's zero. Data interface inputs use the stack's default. */
	UPROPERTY(meta = (PythonReadWrite))
	FNiagaraApiLiteral Default;
};

/** A module written as Custom USL: the values it reads and writes, and its code. Set and read whole by code_modules. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraCodeModuleDefinition"))
struct FNiagaraApiCodeModuleDefinition
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadWrite))
	TArray<FNiagaraApiCodeModuleParameter> Inputs;

	/**
	 * In a simulation stage, the Emitter values written are those of the data interface it iterates over, such as Emitter.Grid.Value, or
	 * StackContext.Value. A stage iterating over a data interface does not store Particles values.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TArray<FNiagaraApiCodeModuleParameter> Outputs;

	/**
	 * Custom USL assigning the outputs from the inputs. Data interface inputs are called with method syntax, such as Curve.SampleCurve(Age); get_data_interface_functions lists them.
	 * Function scripts are imported by lines at the top, such as import Niagara.Functions.Rotation.MultiplyVectorWithQuaternion; for /Niagara/Functions/Rotation/MultiplyVectorWithQuaternion,
	 * and called by the last part of the path with the script's inputs then an out variable for each output; with one output, the call can also return it, such as
	 * Rotated = MultiplyVectorWithQuaternion(Offset, Rotation);
	 */
	UPROPERTY(meta = (PythonReadWrite))
	FString Code;

	/** The stacks the module can be added to. Empty means ParticleSpawn and ParticleUpdate. */
	UPROPERTY(meta = (PythonReadWrite))
	TArray<ENiagaraEditApiScriptUsage> Usages;
};

/** A function as custom code calls it: one of a data interface's, or a global one such as lerp. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraCodeFunction"))
struct FNiagaraApiCodeFunction
{
	GENERATED_BODY()

	/**
	 * A data interface function's inputs, then an out variable for each output, such as "LoadRenderTargetValue(int IndexX, int IndexY, int MipLevel, out float4 Value)";
	 * with one output, the call can also return it. A global function's types, such as "floatN lerp(floatN A, floatN B, floatN Alpha)", where floatN is float to
	 * float4 and T any float or int type.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FString Signature;

	/** Changes data. A data interface function that does cannot be called inside an if, a ternary or on the right of && or ||. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bChangesData = false;

	/** Why custom code cannot call it, or empty when it can. */
	UPROPERTY(meta = (PythonReadOnly))
	FString UnsupportedReason;

	/** What it does, which can be empty for a data interface function. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;
};

/**
 * Modules written as Custom USL rather than as graphs. A definition generates the module graph Map Get (inputs) -> Custom USL -> Map Set
 * (outputs), as a scratch pad of a system or into a module asset; add_to_stack places it. Setting a definition replaces the module's graph,
 * keeping the script, so modules already in stacks pick up the change, and their inputs still at an old default take the new one. A refused
 * call changes nothing; code that does not compile raises with the compiler's messages. Failures raise script errors.
 */
UCLASS()
class UNiagaraEditApiCodeModules : public UObject
{
	GENERATED_BODY()

public:
	/** The system's scratch pad modules, code modules or not. The script is the identity other calls take. */
	UFUNCTION(meta = (PythonCallable))
	TArray<UNiagaraScript*> GetScratchModules(const UNiagaraSystem* System) const;

	/** Adds a scratch pad module generated from the definition to the system and returns it. Its own stacks and its emitters' can call it. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraScript* CreateScratchModule(UNiagaraSystem* System, FName Name, const FNiagaraApiCodeModuleDefinition& Definition, bool bShouldTransact = true);

	/**
	 * Replaces a scratch pad module's or module asset's graph with the one the definition generates. Raises while an open system editor has
	 * unapplied edits to the scratch pad, or a script editor is open on the asset, and when a simulation stage calling it could not write its outputs.
	 */
	UFUNCTION(meta = (PythonCallable))
	void SetCodeModule(UNiagaraScript* Module, const FNiagaraApiCodeModuleDefinition& Definition, bool bShouldTransact = true);

	/** What set_code_module would refuse the definition for, without changing anything; empty when it is valid. The code is compiled once the parameters are valid. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FString> ValidateCodeModule(const FNiagaraApiCodeModuleDefinition& Definition) const;

	/** The functions code can call on an input of a data interface type, such as a parameter's variable.type, and those it cannot, with why. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiCodeFunction> GetDataInterfaceFunctions(const FNiagaraApiTypeDescriptor& Type) const;

	/** The functions code can call without a data interface, such as lerp and ExecIndex. Function scripts are not listed; the code imports them (see Code). */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiCodeFunction> GetGlobalFunctions() const;

	/**
	 * The lines code needs to call a function script: its import line, its signature and an example call naming each argument after its pin,
	 * as the Custom USL node's Import Function Script menu gives them. Raises with why when code cannot import it.
	 */
	UFUNCTION(meta = (PythonCallable))
	FString DescribeFunctionScript(const UNiagaraScript* Script) const;

	/** The definition a code module was generated from, with each Module input's default. Raises for a module this area did not generate. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiCodeModuleDefinition GetCodeModule(UNiagaraScript* Module) const;

	/** Removes one of the system's scratch pads and the modules calling it from the system's and its emitters' stacks, in one undo step. Raises while an open system editor has unapplied edits to it. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveScratchModule(UNiagaraSystem* System, UNiagaraScript* Module, bool bShouldTransact = true);

	/**
	 * Adds a call to a module, one of the system's scratch pads or a module asset, to a stack at Index in module order, -1 appending. A system
	 * stack takes an empty unreal.NiagaraEmitterHandle(); event handler and simulation stage stacks also take their usage id. Script states from
	 * compilation.get_compile_state give both. Raises for a simulation stage that could not write the module's outputs; a stage changed after is not checked again, and its
	 * compile warns of the values it drops.
	 */
	UFUNCTION(meta = (PythonCallable))
	void AddToStack(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraEditApiScriptUsage Usage, FGuid UsageId, UNiagaraScript* Module, int32 Index = -1, bool bShouldTransact = true);
};
