// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "NiagaraEditApiTypes.generated.h"

class UObject;
struct FNiagaraTypeDefinition;
struct FNiagaraVariableBase;

/**
 * The exact Niagara type of a parameter. Unlike its storage shape, it keeps a position distinct from a vector, an enum's
 * identity, and an object parameter's declared class. Obtained from API results such as binding candidates.
 */
USTRUCT(meta = (ScriptName = "NiagaraTypeDescriptor"))
struct FNiagaraApiTypeDescriptor
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UObject> ClassStructOrEnum;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsStatic = false;

	static FNiagaraApiTypeDescriptor FromTypeDefinition(const FNiagaraTypeDefinition& TypeDefinition);

	/** Validates before constructing, which asserts on an unsupported struct. */
	bool ToTypeDefinition(FNiagaraTypeDefinition& OutTypeDefinition, FString& OutError) const;

	FString ToDisplayString() const;
};

/**
 * A Niagara parameter identified by name and type, without a value. It is not tied to one system, and it is not a
 * persistent ID: after a rename, use the new name or look the parameter up again.
 */
USTRUCT(meta = (ScriptName = "NiagaraVariableDescriptor"))
struct FNiagaraApiVariableDescriptor
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadWrite))
	FName Name;

	UPROPERTY(meta = (PythonReadWrite))
	FNiagaraApiTypeDescriptor Type;

	static FNiagaraApiVariableDescriptor FromVariable(const FNiagaraVariableBase& Variable);

	bool ToVariable(FNiagaraVariableBase& OutVariable, FString& OutError) const;

	FString ToDisplayString() const;
};
