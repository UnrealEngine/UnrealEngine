// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditApi/NiagaraEditApiParameterBindingHandle.h"
#include "EditApi/NiagaraEditApiTypes.h"
#include "UObject/Object.h"

#include "NiagaraEditApiParameterBindings.generated.h"

/**
 * Parameter bindings are properties on renderers, simulation stages and modules that read their value from a Niagara
 * parameter rather than a constant, such as a simulation stage's iteration source or a mesh entry's LOD level.
 * Failures raise script errors.
 */
UCLASS()
class UNiagaraEditApiParameterBindings : public UObject
{
	GENERATED_BODY()

public:
	/** Includes bindings inside struct array elements, one handle per element. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraParameterBindingHandle> GetBindings(UObject* Owner) const;

	/** The name is None when unbound. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiVariableDescriptor GetBinding(const FNiagaraParameterBindingHandle& Handle) const;

	/** Parameters set_binding will accept, from the owning system and emitter graphs. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiVariableDescriptor> GetCandidates(const FNiagaraParameterBindingHandle& Handle) const;

	/** Raises unless Parameter matches a candidate in name and type, or when the owner's current settings make the binding inapplicable. A static candidate also accepts its non-static form, as get_binding can report it. */
	UFUNCTION(meta = (PythonCallable))
	void SetBinding(const FNiagaraParameterBindingHandle& Handle, const FNiagaraApiVariableDescriptor& Parameter, bool bShouldTransact = true);

	/** Raises for a binding kind with no default, or when the owner's current settings make the binding inapplicable. */
	UFUNCTION(meta = (PythonCallable))
	void ResetBinding(const FNiagaraParameterBindingHandle& Handle, bool bShouldTransact = true);
};
