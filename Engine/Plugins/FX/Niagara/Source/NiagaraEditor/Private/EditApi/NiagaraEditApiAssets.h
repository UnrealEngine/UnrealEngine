// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/Object.h"

#include "NiagaraEditApiAssets.generated.h"

class UNiagaraSystem;
class UNiagaraEmitter;

/** Creates Niagara asset UObjects for subsequent property and structural edits. Creation registers the asset but does not save it. */
UCLASS()
class UNiagaraEditApiAssets : public UObject
{
	GENERATED_BODY()

public:
	/** Returns a default system ready for editing; compilation may still be pending. Rejects invalid or occupied destinations with a script error. PackagePath is a content folder such as /Game/FX. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraSystem* CreateSystem(const FString& AssetName, const FString& PackagePath);

	/** Returns a default emitter asset without adding it to a system. Rejects invalid or occupied destinations with a script error. PackagePath is a content folder such as /Game/FX. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraEmitter* CreateEmitter(const FString& AssetName, const FString& PackagePath);
};
