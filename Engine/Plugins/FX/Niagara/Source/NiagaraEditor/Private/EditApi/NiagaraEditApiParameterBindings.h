// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditApi/NiagaraEditApiLiteral.h"
#include "EditApi/NiagaraEditApiParameterBindingHandle.h"
#include "EditApi/NiagaraEditApiTypes.h"
#include "UObject/Object.h"

#include "NiagaraEditApiParameterBindings.generated.h"

/**
 * Parameter bindings are properties on renderers, simulation stages and modules that read their value from a Niagara
 * parameter rather than a constant, such as a simulation stage's iteration source, a mesh entry's LOD level or a renderer material
 * parameter (renderers.add_material_parameter). Many also hold a constant they use while unbound. Failures raise script errors.
 */
UCLASS()
class UNiagaraEditApiParameterBindings : public UObject
{
	GENERATED_BODY()

public:
	/** Includes bindings inside struct array elements, one handle per element. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraParameterBindingHandle> GetBindings(UObject* Owner) const;

	/** Unbound, an empty descriptor: name None and no type. get_constant has the value an unbound binding uses, and its type. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiVariableDescriptor GetBinding(const FNiagaraParameterBindingHandle& Handle) const;

	/**
	 * Parameters set_binding will accept, from the owning system and emitter graphs. Types must match the binding's exactly, so an empty
	 * list can mean a parameter exists with another type, such as a subclass; set_binding's refusal names the type it takes.
	 */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiVariableDescriptor> GetCandidates(const FNiagaraParameterBindingHandle& Handle) const;

	/** Raises unless Parameter matches a candidate in name and type, or when the owner's current settings make the binding inapplicable. A static candidate also accepts its non-static form, as get_binding can report it. */
	UFUNCTION(meta = (PythonCallable))
	void SetBinding(const FNiagaraParameterBindingHandle& Handle, const FNiagaraApiVariableDescriptor& Parameter, bool bShouldTransact = true);

	/** Raises for a binding kind with no default, or when the owner's current settings make the binding inapplicable. */
	UFUNCTION(meta = (PythonCallable))
	void ResetBinding(const FNiagaraParameterBindingHandle& Handle, bool bShouldTransact = true);

	/** Unbinds, so the binding uses its constant. A material parameter's constant becomes its material's default. Raises for a binding kind that is always bound. */
	UFUNCTION(meta = (PythonCallable))
	void ClearBinding(const FNiagaraParameterBindingHandle& Handle, bool bShouldTransact = true);

	/**
	 * The constant the binding uses while unbound, which is what clear_binding would leave on a bound one. Its type is the one set_constant
	 * takes. Raises for a binding without a constant, such as a material double vector parameter.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral GetConstant(const FNiagaraParameterBindingHandle& Handle) const;

	/**
	 * Unbinds and sets the constant, in one undo step. Value must have get_constant's type exactly, made with the literals area, such as
	 * literals.make_color for a vector material parameter or make_object with a texture for a texture parameter.
	 */
	UFUNCTION(meta = (PythonCallable))
	void SetConstant(const FNiagaraParameterBindingHandle& Handle, const FNiagaraApiLiteral& Value, bool bShouldTransact = true);
};
