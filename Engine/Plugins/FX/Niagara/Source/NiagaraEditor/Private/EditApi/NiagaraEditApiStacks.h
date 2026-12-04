// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditApi/NiagaraEditApiCompilationTypes.h"
#include "EditApi/NiagaraEditApiLiteral.h"
#include "Misc/Guid.h"
#include "NiagaraEmitterHandle.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "NiagaraEditApiStacks.generated.h"

class UNiagaraScript;
class UNiagaraSystem;

/** Identifies a placed module within its stack, not the script it calls; read it from get_modules or add_module. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraModuleId"))
struct FNiagaraApiModuleId
{
	GENERATED_BODY()

	FNiagaraApiModuleId() = default;
	explicit FNiagaraApiModuleId(const FGuid& InValue) : Value(InValue) {}
	const FGuid& GetGuid() const { return Value; }

	bool operator==(const FNiagaraApiModuleId& Other) const { return Value == Other.Value; }
	friend uint32 GetTypeHash(const FNiagaraApiModuleId& Id) { return GetTypeHash(Id.Value); }

private:
	UPROPERTY(meta = (ScriptNoExport))
	FGuid Value;
};

/** Python compares ids by value, so an id matches the one a record lists. */
template<>
struct TStructOpsTypeTraits<FNiagaraApiModuleId> : public TStructOpsTypeTraitsBase2<FNiagaraApiModuleId>
{
	enum { WithIdenticalViaEquality = true };
};

/** A version of a module script, read from get_script_versions or a module's script_version. Empty selects the script's exposed version. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraScriptVersionId"))
struct FNiagaraApiScriptVersionId
{
	GENERATED_BODY()

	FNiagaraApiScriptVersionId() = default;
	explicit FNiagaraApiScriptVersionId(const FGuid& InValue) : Value(InValue) {}
	const FGuid& GetGuid() const { return Value; }

	bool operator==(const FNiagaraApiScriptVersionId& Other) const { return Value == Other.Value; }
	friend uint32 GetTypeHash(const FNiagaraApiScriptVersionId& Id) { return GetTypeHash(Id.Value); }

private:
	UPROPERTY(meta = (ScriptNoExport))
	FGuid Value;
};

/** Python compares ids by value, so an id matches the one a record lists. */
template<>
struct TStructOpsTypeTraits<FNiagaraApiScriptVersionId> : public TStructOpsTypeTraitsBase2<FNiagaraApiScriptVersionId>
{
	enum { WithIdenticalViaEquality = true };
};

/** One version of a module script, as it was when read. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraScriptVersionInfo"))
struct FNiagaraApiScriptVersion
{
	GENERATED_BODY()

	/** Pass it to add_module to call this version. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraApiScriptVersionId Id;

	/** Changes when the version breaks the modules calling the one before. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 MajorVersion = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 MinorVersion = 0;

	/** The version add_module calls when given an empty version, as the stack's add menu does. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bExposed = false;

	/** False when the script's author hid this version from the stack's version menu; prefer visible versions. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bVisibleInVersionSelector = true;

	/** What the script's author said changed in this version; often empty. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ChangeDescription;
};

/** One module in a stack, as it was when read; read it again after an edit. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraModule"))
struct FNiagaraApiModule
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraApiModuleId Id;

	/** Its place in the stack's execution order, counting disabled modules, from 0. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Index = INDEX_NONE;

	/** The module script it calls; None for Set Parameters. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraScript> Script = nullptr;

	/** The version of Script it calls; empty for Set Parameters and for a script without versions. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraApiScriptVersionId ScriptVersion;

	/** False when any of its nodes is disabled, which for only some of them only a graph edit outside the stack leaves; set_module_enabled sets them all. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bEnabled = true;

	/** Comes from the emitter's parent, so only the parent can move or remove it. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bInherited = false;

	/** The parameters a Set Parameters module writes, in order; empty for other modules. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNiagaraApiVariableDescriptor> Targets;
};

/** One parameter a Set Parameters module writes and the value it sets it to; pass a list of them to add_set_parameters. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraAssignmentEntry"))
struct FNiagaraApiAssignmentEntry
{
	GENERATED_BODY()

	/** The parameter by its full name, such as Particles.Color, and its type. */
	UPROPERTY(meta = (PythonReadWrite))
	FNiagaraApiVariableDescriptor Target;

	/** Must have exactly Target's type. Object literals are not supported. */
	UPROPERTY(meta = (PythonReadWrite))
	FNiagaraApiLiteral Value;
};

/** The module stack of one script, addressed by its emitter, usage and usage id; read it again after adding or removing emitters, event handlers or simulation stages. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraScriptStack"))
struct FNiagaraApiScriptStack
{
	GENERATED_BODY()

	/** The emitter the stack belongs to; empty for the system's own stacks. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraEmitterHandle EmitterHandle;

	/** Several stacks share ParticleEvent and SimulationStage; UsageId tells them apart. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiScriptUsage Usage = ENiagaraEditApiScriptUsage::None;

	/** The event handler's or simulation stage's usage id; empty for the other stacks. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid UsageId;
};

/**
 * Module stacks and the modules in them: read a stack's modules in order, add a module asset, scratch pad or Set Parameters module at an exact
 * place, and enable, disable or remove a module. A stack is read from get_system_stacks or get_emitter_stacks; an emitter is addressed by its handle, one of
 * system.get_editor_property("emitter_handles").
 *
 * Stack and module records are snapshots: read them again after an edit. A failure raises and leaves the asset unchanged. An edit is one undo
 * step, titled as the stack titles the same edit, and has the system recompile; it does not wait for the compile.
 */
UCLASS()
class UNiagaraEditApiStacks : public UObject
{
	GENERATED_BODY()

public:
	/** System Spawn, then System Update. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiScriptStack> GetSystemStacks(const UNiagaraSystem* System) const;

	/** Emitter Spawn, Emitter Update, Particle Spawn and Particle Update, then each event handler's and simulation stage's in order. Refused for a lightweight emitter, which has none. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiScriptStack> GetEmitterStacks(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const;

	/** In execution order, counting disabled and inherited modules. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiModule> GetModules(const UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack) const;

	/** Refused once the module has left the stack. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiModule GetModule(const UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId) const;

	/** Every version of Script, lowest first, including those hidden from the stack's version menu; empty for a script without versions. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiScriptVersion> GetScriptVersions(const UNiagaraScript* Script) const;

	/**
	 * Adds a call to Script, a module asset or one of the system's or the emitter's scratch pads, at Index in execution order, -1 appending, and
	 * initializes its inputs as the stack's add menu does. Version, one of get_script_versions, selects the script version, empty the exposed one.
	 * Refused when the script does not support the stack, or a simulation stage could not write a code module's outputs.
	 */
	UFUNCTION(meta = (PythonCallable, CPP_Default_Version = "()"))
	FNiagaraApiModule AddModule(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, UNiagaraScript* Script, int32 Index, const FNiagaraApiScriptVersionId& Version, bool bShouldTransact = true);

	/**
	 * Adds a Set Parameters module, the one get_modules lists with no script, writing each of Entries at Index in execution order, -1 appending.
	 * Refused with no entries, a parameter written twice, a value not of its parameter's type, or a value the module cannot be added holding,
	 * such as an object.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiModule AddSetParameters(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const TArray<FNiagaraApiAssignmentEntry>& Entries, int32 Index, bool bShouldTransact = true);

	/**
	 * Has a Set Parameters module, one get_modules lists with no script, also write Entry after its other entries, setting its input up as the stack's add button does, and returns the
	 * module read again. Refused for another module, an inherited one, a parameter it writes already, or a value not of the parameter's type or one the module cannot hold, such as an object.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiModule AddSetParametersEntry(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, const FNiagaraApiAssignmentEntry& Entry, bool bShouldTransact = true);

	/**
	 * Stops a Set Parameters module writing Target, one of its targets, removing the value it set, and when nothing else writes Target clears what read it, as remove_module does. Returns
	 * the module read again; removing the last entry leaves an empty module. Refused for another module, an inherited one, or a target it does not write with that type.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiModule RemoveSetParametersEntry(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, const FNiagaraApiVariableDescriptor& Target, bool bShouldTransact = true);

	/** Enables or disables the whole module, including its input nodes. */
	UFUNCTION(meta = (PythonCallable))
	void SetModuleEnabled(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, bool bEnabled, bool bShouldTransact = true);

	/** Removes the module and what only it used, such as its data interfaces; the script it called is kept. Refused for an inherited module. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveModule(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, bool bShouldTransact = true);
};
