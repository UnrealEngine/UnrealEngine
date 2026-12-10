// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "NiagaraDiffLibrary.generated.h"

class UNiagaraEmitter;
class UNiagaraScript;
class UNiagaraSystem;

/** Compares Niagara systems, emitters and scripts from Python or Blueprint, e.g. unreal.NiagaraDiffLibrary.diff_systems(old, new). Reports are the diff window's Copy as Text output. */
UCLASS()
class UNiagaraDiffLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Returns a text report of what changed from OldSystem to NewSystem, or an empty string if either is null. Cosmetic changes such as parent emitter versions are left out unless bIncludeCosmetic is set. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffSystems(UNiagaraSystem* OldSystem, UNiagaraSystem* NewSystem, bool bIncludeCosmetic = false);

	/** Returns a text report of what changed from the system saved in OldFilePath (a .uasset on disk, e.g. a backup) to System, or an empty string if either can't be loaded. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffSystemAgainstFile(const FString& OldFilePath, UNiagaraSystem* System, bool bIncludeCosmetic = false);

	/** Returns a text report of the unsaved changes in System, compared with its package on disk, or an empty string if it has never been saved. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffSystemAgainstSaved(UNiagaraSystem* System, bool bIncludeCosmetic = false);

	/** Returns a text report of what changed from OldScript to NewScript, or an empty string if either is null. Cosmetic changes such as node positions are left out unless bIncludeCosmetic is set. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffScripts(UNiagaraScript* OldScript, UNiagaraScript* NewScript, bool bIncludeCosmetic = false);

	/** Returns a text report of what changed from the script saved in OldFilePath (a .uasset on disk, e.g. a backup) to Script, or an empty string if either can't be loaded. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffScriptAgainstFile(const FString& OldFilePath, UNiagaraScript* Script, bool bIncludeCosmetic = false);

	/** Returns a text report of the unsaved changes in Script, compared with its package on disk, or an empty string if it has never been saved. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffScriptAgainstSaved(UNiagaraScript* Script, bool bIncludeCosmetic = false);

	/** Returns a text report of what changed between two versions of Script, given as "Major.Minor" e.g. "1.0" and "2.1", or an empty string if either version doesn't exist. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffScriptVersions(UNiagaraScript* Script, const FString& OldVersion, const FString& NewVersion, bool bIncludeCosmetic = false);

	/** Opens the side by side diff window. Returns false if either system is null. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static bool OpenDiffWindow(UNiagaraSystem* OldSystem, UNiagaraSystem* NewSystem);

	/** Opens the side by side script diff window on each script's exposed version. Returns false if either script is null. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static bool OpenScriptDiffWindow(UNiagaraScript* OldScript, UNiagaraScript* NewScript);

	/** Opens the side by side script diff window on two versions of Script, given as "Major.Minor". Returns false if the script is null or either version doesn't exist. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static bool OpenScriptVersionDiffWindow(UNiagaraScript* Script, const FString& OldVersion, const FString& NewVersion);

	/** Returns a text report of what changed from OldEmitter to NewEmitter across all their versions, or an empty string if either is null. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffEmitters(UNiagaraEmitter* OldEmitter, UNiagaraEmitter* NewEmitter, bool bIncludeCosmetic = false);

	/** Returns a text report of what changed from the emitter saved in OldFilePath (a .uasset on disk, e.g. a backup) to Emitter, or an empty string if either can't be loaded. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffEmitterAgainstFile(const FString& OldFilePath, UNiagaraEmitter* Emitter, bool bIncludeCosmetic = false);

	/** Returns a text report of the unsaved changes in Emitter, compared with its package on disk, or an empty string if it has never been saved. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffEmitterAgainstSaved(UNiagaraEmitter* Emitter, bool bIncludeCosmetic = false);

	/** Returns a text report of what changed between two versions of Emitter, given as "Major.Minor", or an empty string if either version doesn't exist. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static FString DiffEmitterVersions(UNiagaraEmitter* Emitter, const FString& OldVersion, const FString& NewVersion, bool bIncludeCosmetic = false);

	/** Opens the side by side emitter diff window on each emitter's exposed version. Returns false if either emitter is null. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static bool OpenEmitterDiffWindow(UNiagaraEmitter* OldEmitter, UNiagaraEmitter* NewEmitter);

	/** Opens the side by side emitter diff window on two versions of Emitter, given as "Major.Minor". Returns false if the emitter is null or either version doesn't exist. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static bool OpenEmitterVersionDiffWindow(UNiagaraEmitter* Emitter, const FString& OldVersion, const FString& NewVersion);
};
