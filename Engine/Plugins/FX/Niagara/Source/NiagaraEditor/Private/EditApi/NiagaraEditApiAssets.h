// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/Object.h"

#include "NiagaraEditApiAssets.generated.h"

class UNiagaraEmitter;
class UNiagaraScript;
class UNiagaraSystem;

/** The kinds of script asset the content browser creates. */
UENUM(meta = (PythonType))
enum class ENiagaraEditApiScriptAssetKind : uint8
{
	Module,
	DynamicInput,
	Function,
};

/** Creates Niagara asset UObjects for subsequent property and structural edits. Creation registers the asset but does not save it. */
UCLASS()
class UNiagaraEditApiAssets : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Returns a system ready for editing: a copy of Template, or a default system without one. Compilation may still be pending. Rejects a Template that is not an asset, or an invalid or occupied destination, with a
	 * script error. PackagePath is a content folder such as /Game/FX.
	 */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraSystem* CreateSystem(const FString& AssetName, const FString& PackagePath, UNiagaraSystem* Template = nullptr);

	/**
	 * Returns an emitter asset without adding it to a system, as the New Emitter dialog makes it: inheriting from Template when it is inheritable and copying it otherwise, or the
	 * default empty emitter without one. Rejects a Template that is not an asset, such as an emitter in a system, or an invalid or occupied destination, with a script error. PackagePath is a content folder such as /Game/FX.
	 */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraEmitter* CreateEmitter(const FString& AssetName, const FString& PackagePath, UNiagaraEmitter* Template = nullptr);

	/** Returns a script asset of Kind with the default graph the content browser gives it. Rejects an invalid or occupied destination with a script error. PackagePath is a content folder such as /Game/FX. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraScript* CreateScript(const FString& AssetName, const FString& PackagePath, ENiagaraEditApiScriptAssetKind Kind);
};
