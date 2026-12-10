// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditApi/NiagaraEditApiCompilationTypes.h"
#include "UObject/Object.h"

#include "NiagaraEditApiCompilation.generated.h"

class UNiagaraSystem;

/**
 * Whether a system is ready and whether it runs as expected, answered without rendering it.
 *
 * Edits queue compiles that finish later, so a system read or simulated straight after an edit runs its old scripts. Call compile
 * before relying on compiled results, and validate before claiming an effect works: an effect can compile cleanly and still spawn
 * nothing, or spawn particles that draw nothing.
 *
 * None of these calls changes what the asset holds, though a forced compile marks it modified, and save writes its package. A null or
 * unusable argument raises.
 */
UCLASS()
class UNiagaraEditApiCompilation : public UObject
{
	GENERATED_BODY()

public:
	/** Reads the current state without requesting or waiting for a compile, so it is cheap to call after every edit. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiCompileState GetCompileState(const UNiagaraSystem* System) const;

	/**
	 * Compiles the system unless it is already up to date (always, with bForce), then waits up to TimeoutSeconds and returns the
	 * state: UpToDate succeeded, Failed failed, Compiling timed out and Stale means the source kept changing. On success, components
	 * already running the system run the new scripts. Translation warnings are only raised by a compile that translates, so a result
	 * restored from the cache may lack them; bForce translates again.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiCompileState Compile(UNiagaraSystem* System, bool bForce = false, float TimeoutSeconds = 60.0f) const;

	/**
	 * Compiles as compile does, then saves the system's package when the result is UpToDate, and returns the state; any other status saves
	 * nothing. Saving otherwise waits for a running compile with no time limit. As the system editor's save does, a system open for editing is
	 * compiled and saved without its editor-only compile settings, which are turned back on after; the state returned is that of the save, and
	 * get_compile_state shows the compile for editing that follows. Raises when the save fails, such as for a system
	 * that is not a saved asset or a file that cannot be written, and in an editor that does not compile shaders. To save a system that does not
	 * compile, use unreal.EditorAssetLibrary.save_loaded_asset.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiCompileState Save(UNiagaraSystem* System, float TimeoutSeconds = 60.0f) const;

	/** Compile diagnostics from each script's last compile plus the stack's issues, except dismissed ones. Stack issues are left out while a compile runs. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraEditApiDiagnostic> GetDiagnostics(UNiagaraSystem* System) const;

	/** The HLSL generated for one script by its last compile; raises when the script is stale. Script states from get_compile_state give the arguments, with an empty handle for the system's scripts. */
	UFUNCTION(meta = (PythonCallable))
	FString GetGeneratedHlsl(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraEditApiScriptUsage Usage, FGuid UsageId) const;

	/**
	 * Runs the system on its own component in a preview world, never a placed one, and samples every frame through a simulation
	 * cache. Raises unless the system is up to date; call compile first. At most 3600 frames. Needs an editor that renders, not -nullrhi.
	 * Samples particles only, not data interfaces such as grids or render targets. For rendered frames, use the baker's
	 * unreal.NiagaraBakerFunctionLibrary.preview_niagara_system.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiSimulationSample Simulate(UNiagaraSystem* System, float Seconds = 1.0f, float FramesPerSecond = 30.0f) const;

	/**
	 * Compiles, collects diagnostics, simulates for Seconds (at most 120) and checks each emitter spawns particles it can draw. Read Summary first.
	 * It does not check that the particle inputs a material reads, such as Particle Relative Time, are written by the emitter, or that
	 * simulation stages write the data interfaces they iterate; preview_niagara_system shows what renders.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiValidationReport Validate(UNiagaraSystem* System, float Seconds = 1.0f) const;
};
