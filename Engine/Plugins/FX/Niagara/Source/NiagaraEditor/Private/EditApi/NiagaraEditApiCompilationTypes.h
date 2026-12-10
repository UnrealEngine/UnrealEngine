// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "NiagaraCommon.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraShared.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "NiagaraEditApiCompilationTypes.generated.h"

class UNiagaraScript;

UENUM(meta = (PythonType))
enum class ENiagaraEditApiCompileStatus : uint8
{
	/** Every script matches the current source and compiled without errors. */
	UpToDate,
	/** The source changed after the last compile, so components would run what the stack no longer shows. */
	Stale,
	/** A compile is queued, running, or still building GPU shaders; returned by compile, it timed out without cancelling anything. */
	Compiling,
	/** The last compile of the current source failed; nothing it runs is reliable. */
	Failed,
};

/** Where a diagnostic was raised; stack diagnostics can carry fixes, compile diagnostics an HLSL line. */
UENUM(meta = (PythonType))
enum class ENiagaraEditApiDiagnosticKind : uint8
{
	/** Raised by translating or compiling a script. */
	Compile,
	/** Raised by the stack's checks, such as a module missing a dependency. */
	Stack,
};

/** Which script a compile builds, or where in the stack a diagnostic is. */
UENUM(meta = (PythonType))
enum class ENiagaraEditApiScriptUsage : uint8
{
	/** Not about one script, such as an emitter or renderer setting. */
	None,
	SystemSpawn,
	SystemUpdate,
	/** Compiled into the system scripts rather than on its own. */
	EmitterSpawn,
	/** Compiled into the system scripts rather than on its own. */
	EmitterUpdate,
	ParticleSpawn,
	ParticleUpdate,
	ParticleEvent,
	SimulationStage,
	/** A GPU emitter's particle scripts and stages, compiled together. */
	GpuCompute,
};

namespace UE::Niagara::EditApi
{
	/** Both particle spawn usages are ParticleSpawn. */
	ENiagaraEditApiScriptUsage ToApiUsage(ENiagaraScriptUsage Usage);

	/** The usage of the stack Usage names. False for None and GpuCompute, which name no stack. */
	bool ToStackUsage(ENiagaraEditApiScriptUsage Usage, ENiagaraScriptUsage& OutUsage);

	/** The stacks a module with this FVersionedNiagaraScriptData::ModuleUsageBitmask can be added to, in enum order. */
	TArray<ENiagaraEditApiScriptUsage> GetModuleUsages(int32 ModuleUsageBitmask);
}

/** One script a compile of the system builds. Usage, usage id and the emitter handle address it in get_generated_hlsl. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiScriptCompileState
{
	GENERATED_BODY()

	/** The emitter the script belongs to; its id is invalid for the system's own scripts. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraEmitterHandle EmitterHandle;

	/** Which of the emitter's or system's scripts this is. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiScriptUsage Usage = ENiagaraEditApiScriptUsage::None;

	/** Tells event handler and simulation stage scripts of one emitter apart. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid UsageId;

	/** Never Compiling; that is the system's state. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiCompileStatus Status = ENiagaraEditApiCompileStatus::UpToDate;
};

/** Where a diagnostic comes from. Fields that don't apply stay empty. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiDiagnosticLocation
{
	GENERATED_BODY()

	/** The emitter it is in; its id is invalid for the system's own scripts and stack entries. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraEmitterHandle EmitterHandle;

	/** The script or stack group it is in. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiScriptUsage ScriptUsage = ENiagaraEditApiScriptUsage::None;

	/** The module's name as the stack shows it, such as SpawnRate, kept as text because one script can be used by several modules; an error in a dynamic input names the module it feeds. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ModuleName;

	/** The module's script asset, or the scratch pad script. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNiagaraScript> ModuleScript;

	/** Guids of the function call nodes from the module down to the one that raised it, outermost first, when it is nested in dynamic inputs or functions. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGuid> FunctionPath;

	/** The module input it is about, such as SpawnRate; none when it is about the whole module. */
	UPROPERTY(meta = (PythonReadOnly))
	FName InputName;

	/** -1 unless it is about a renderer. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 RendererIndex = INDEX_NONE;

	/** The graph node that raised a compile diagnostic, in the innermost graph of FunctionPath. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid NodeGuid;
};

/** One error, warning or note from compiling the system or from its stack. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiDiagnostic
{
	GENERATED_BODY()

	/** Error, Warning or Display; Log events are left out. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraCompileEventSeverity Severity = ENiagaraCompileEventSeverity::Display;

	/** Whether compiling or the stack raised it. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiDiagnosticKind Kind = ENiagaraEditApiDiagnosticKind::Compile;

	/** The full description, as the compiler or stack wrote it. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Message;

	/** A one-line summary, when the source gives one. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ShortDescription;

	/** Where in the system it was raised. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraEditApiDiagnosticLocation Location;

	/** Raised in a script this one depends on, so the fix is in that script rather than here. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bFromDependency = false;

	/** The line in get_generated_hlsl, or -1 when the compiler didn't give one. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 HlslLine = INDEX_NONE;

	/** What each of the stack's fixes for this would do. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Fixes;
};

/** Whether the system's compiled scripts match its source, and what their last compile raised. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiCompileState
{
	GENERATED_BODY()

	/** The whole system's status: Compiling while any compile runs, otherwise the worst of its scripts. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiCompileStatus Status = ENiagaraEditApiCompileStatus::UpToDate;

	/** Each script a compile of the system builds. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNiagaraEditApiScriptCompileState> Scripts;

	/** From the last compile of each script, so stale ones report what their old source raised. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNiagaraEditApiDiagnostic> Diagnostics;
};

/** One emitter of a short simulation, sampled every frame. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiEmitterSample
{
	GENERATED_BODY()

	/** The emitter sampled; its emitter mode tells standard and lightweight emitters apart. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraEmitterHandle EmitterHandle;

	/** Always CPUSim for lightweight emitters. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraSimTarget SimTarget = ENiagaraSimTarget::CPUSim;

	/** Live particles at the end of each frame. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<int32> ParticleCounts;

	/** The most live particles in any frame. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 PeakCount = 0;

	/** Live particles at the end of the last frame. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 FinalCount = 0;

	/** False when no renderer reads a size, or one reads a size the emitter never writes and so draws at its own default size. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bWritesSize = false;

	/** The largest particle size a renderer reads across every frame: a sprite's smaller dimension, a mesh's largest scale or a ribbon's width. 0 with particles means they draw at zero size. */
	UPROPERTY(meta = (PythonReadOnly))
	float MaxDrawnSize = 0.0f;

	/** A position or drawn size was NaN or infinite in some frame. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasNonFiniteValues = false;
};

/** A short simulation of a system in a preview world. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiSimulationSample
{
	GENERATED_BODY()

	/** How long it simulated. */
	UPROPERTY(meta = (PythonReadOnly))
	float Seconds = 0.0f;

	/** The fixed rate it ticked and sampled at. */
	UPROPERTY(meta = (PythonReadOnly))
	float FramesPerSecond = 0.0f;

	/** Enabled emitters, in handle order. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNiagaraEditApiEmitterSample> Emitters;
};

/** Whether a system runs as expected: compiled, free of errors, spawning, and drawing what it spawns. */
USTRUCT(meta = (PythonType))
struct FNiagaraEditApiValidationReport
{
	GENERATED_BODY()

	/** No compile or stack errors, something spawned, and no emitter problem other than one emitter spawning nothing. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bOk = false;

	/** Status after compiling; Compiling means the compile timed out. */
	UPROPERTY(meta = (PythonReadOnly))
	ENiagaraEditApiCompileStatus CompileStatus = ENiagaraEditApiCompileStatus::UpToDate;

	/** Errors, warnings and info from compiling and from the stack; warnings are listed, not gated on. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNiagaraEditApiDiagnostic> Diagnostics;

	/** Some emitter had a live particle in some frame. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSpawnsParticles = false;

	/** Enabled emitters, in handle order; empty when the compile did not succeed. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNiagaraEditApiEmitterSample> Emitters;

	/** One line per problem that set bOk false, then each emitter that spawned nothing, then one per warning; emitter lines start with the emitter's name. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Summary;
};
