// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditApi/NiagaraEditApiStacks.h"
#include "UObject/Object.h"

#include "NiagaraEditApiScripts.generated.h"

class UNiagaraScript;

/** Versions of Niagara script assets, such as modules and dynamic inputs, as their version panel edits them. stacks.get_script_versions lists them. */
UCLASS()
class UNiagaraEditApiScripts : public UObject
{
	GENERATED_BODY()

public:
	/** Turns on versioning for a script asset, whose graph becomes version 1.0. Raises when it is already on, or while the script is open in a script editor. */
	UFUNCTION(meta = (PythonCallable))
	void EnableVersioning(UNiagaraScript* Script, bool bShouldTransact = true);

	/** Adds version Major.Minor to a script asset with versioning on and returns its id; the exposed version stays as it is. Raises for 1.0, a major version below 1 or a version it has. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiScriptVersionId AddVersion(UNiagaraScript* Script, int32 MajorVersion, int32 MinorVersion, bool bShouldTransact = true);

	/** Makes a version of a script asset the one new calls get. Raises for an unknown version or the exposed one. */
	UFUNCTION(meta = (PythonCallable))
	void ExposeVersion(UNiagaraScript* Script, const FNiagaraApiScriptVersionId& VersionId, bool bShouldTransact = true);

	/** Deletes a version of a script asset and its graph; calls to it are left to the script's version fix-ups. Raises for the exposed version or 1.0. */
	UFUNCTION(meta = (PythonCallable))
	void DeleteVersion(UNiagaraScript* Script, const FNiagaraApiScriptVersionId& VersionId, bool bShouldTransact = true);
};
