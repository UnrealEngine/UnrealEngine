// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "NiagaraTypes.h"
#include "Templates/Function.h"

class UObject;
class UScriptStruct;
class UStruct;

#if WITH_EDITORONLY_DATA

enum class ENiagaraParameterBindingKind : uint8
{
	ParameterBinding,
	UserParameterBinding,
	VariableAttributeBinding,
	VariableDataInterfaceBinding,
	/** Carries no type, so match these on name alone. */
	ScriptVariableBinding,
	Distribution,
	DistributionExpression,
	/** Any other FNiagaraParameterBindingInterface, such as a plugin's; Binding points at one. */
	BindingInterface,
};

/** A binding with no parameter set is still reported, so check Parameter before treating it as a usage. */
struct FNiagaraParameterReference
{
	FNiagaraVariableBase Parameter;

	/** Differs from Parameter only for Emitter-namespace bindings. Invalid when the binding has no aliased form. */
	FNiagaraVariableBase AliasedParameter;

	ENiagaraParameterBindingKind Kind = ENiagaraParameterBindingKind::ParameterBinding;

	/** Modify() this before writing through Binding. Null when the walk started from a loose struct. */
	UObject* Owner = nullptr;

	void* Binding = nullptr;

	const UScriptStruct* BindingStruct = nullptr;
};

struct FNiagaraParameterReferenceWalkOptions
{
	/** Off by default because following sub-objects from an emitter reaches its entire script graph. */
	bool bFollowSubObjects = false;
};

/**
 * Finds every serialized reference to a Niagara parameter on an object or struct.
 *
 * Descends through sub-structs, containers and instanced structs, unlike the per-binding-type
 * property loops it replaces, which only saw top-level members of a single binding type.
 */
struct FNiagaraParameterReferenceWalk
{
	using FVisitor = TFunctionRef<void(const FNiagaraParameterReference& Reference)>;

	static NIAGARA_API void ForEachReference(UObject* Object, FVisitor Visitor, const FNiagaraParameterReferenceWalkOptions& Options = FNiagaraParameterReferenceWalkOptions());

	/** Reported references have no Owner, which is the signal that they must not be rewritten. */
	static NIAGARA_API void ForEachReference(const UStruct* Struct, const void* Container, FVisitor Visitor, const FNiagaraParameterReferenceWalkOptions& Options = FNiagaraParameterReferenceWalkOptions());
};

#endif // WITH_EDITORONLY_DATA
