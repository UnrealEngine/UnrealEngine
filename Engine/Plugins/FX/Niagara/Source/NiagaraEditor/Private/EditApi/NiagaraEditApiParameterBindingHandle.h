// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PropertyBindingPath.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "NiagaraEditApiParameterBindingHandle.generated.h"

class UObject;

/**
 * Identifies one parameter binding: a property on a renderer, simulation stage or module that takes its value from a
 * Niagara parameter, such as a simulation stage's iteration source or a mesh entry's LOD level. Obtained from
 * parameter_bindings.get_bindings and scoped to that owner object. An array element handle names an index, so adding
 * or removing elements of that array invalidates it; enumerate again after such an edit.
 */
USTRUCT()
struct FNiagaraParameterBindingHandle
{
	GENERATED_BODY()

	FNiagaraParameterBindingHandle() = default;
	FNiagaraParameterBindingHandle(UObject* InOwner, const FPropertyBindingPath& InPath)
		: Owner(InOwner)
		, Path(InPath)
	{
	}

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UObject> Owner;

	/** The binding's property path on the owner: NumIterations, or Meshes[0].LODLevelBinding. */
	UPROPERTY(meta = (PythonReadOnly))
	FPropertyBindingPath Path;

	bool operator==(const FNiagaraParameterBindingHandle& Other) const
	{
		return Owner == Other.Owner && Path == Other.Path;
	}

	/** For messages only, never parsed back. */
	FString ToDisplayString() const
	{
		return Path.ToString();
	}
};
