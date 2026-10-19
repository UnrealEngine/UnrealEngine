// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "NiagaraDiffLibrary.generated.h"

class UNiagaraSystem;

/** Compares Niagara systems from Python or Blueprint, e.g. unreal.NiagaraDiffLibrary.diff_systems(old, new). Reports are the diff window's Copy as Text output. */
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

	/** Opens the side by side diff window. Returns false if either system is null. */
	UFUNCTION(BlueprintCallable, Category = "Niagara|Diff")
	static bool OpenDiffWindow(UNiagaraSystem* OldSystem, UNiagaraSystem* NewSystem);
};
