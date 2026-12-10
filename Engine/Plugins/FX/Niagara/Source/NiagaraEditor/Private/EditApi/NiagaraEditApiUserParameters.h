// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EditApi/NiagaraEditApiLiteral.h"
#include "UObject/Object.h"

#include "NiagaraEditApiUserParameters.generated.h"

class UNiagaraSystem;

/** User parameter definitions and defaults on a system asset, independent of component overrides. Use exact User.* names. Operations that would follow or introduce a conflicting short-name redirect raise a script error. */
UCLASS()
class UNiagaraEditApiUserParameters : public UObject
{
	GENERATED_BODY()

public:
	/** Includes types without a literal conversion. Returned descriptors do not follow later renames. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiVariableDescriptor> GetUserParameters(UNiagaraSystem* System) const;

	/** Data interfaces are detached copies; object values retain the referenced object. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral GetUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable) const;

	/** Updates an existing exact name/type. Copies DI contents into the system-owned instance. */
	UFUNCTION(meta = (PythonCallable))
	void SetUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, const FNiagaraApiLiteral& Value, bool bShouldTransact = true);

	/** Rejects an existing name, including one with a different type, before changing the asset. */
	UFUNCTION(meta = (PythonCallable))
	void CreateUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, const FNiagaraApiLiteral& InitialValue, bool bShouldTransact = true);

	/** Repairs references and bindings. Rejects a conflicting name; returns the descriptor to use after the rename. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiVariableDescriptor RenameUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, FName NewName, bool bShouldTransact = true);

	/** Uses editor deletion behavior to repair references and bindings. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, bool bShouldTransact = true);
};
