// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "NiagaraEmitterBase.h"
#include "NiagaraParameterBindingInterface.h"
#include "PropertyBindingPath.h"
#include "Templates/UniquePtr.h"
#include "UObject/StrongObjectPtr.h"

class FProperty;
class FStructOnScope;
class FStructProperty;
class UObject;
class UScriptStruct;

namespace UE::Niagara::ParameterBindings
{
	/** Where one binding sits on its owner. Path is the identity; the pointers are resolved from it and invalidated by any edit to a containing array. */
	struct FParameterBindingLocation
	{
		UObject* Owner = nullptr;

		/** NumIterations, or Meshes[0].LODLevelBinding. */
		FPropertyBindingPath Path;

		FNiagaraParameterBindingInterface* Binding = nullptr;
		const FStructProperty* BindingProperty = nullptr;

		/** The owner's property that contains the binding: the binding itself, or its struct or struct array. */
		FProperty* MemberProperty = nullptr;

		/** Set for a binding nested in a struct or struct array: the struct the binding is a member of. */
		const UScriptStruct* ContainerStruct = nullptr;

		FString ToDisplayString() const
		{
			return Path.ToString();
		}
	};

	/** Excludes deprecated bindings, which UHT reflects without their _DEPRECATED suffix but which have no EditAnywhere. */
	bool IsParameterBindingProperty(const FProperty& Property);

	/** Invalid for an owner outside an emitter. */
	FVersionedNiagaraEmitterBase ResolveBindingEmitter(const UObject& Owner);

	/** Includes bindings one struct or struct array deep. */
	TArray<FParameterBindingLocation> GetParameterBindingLocations(UObject& Owner);

	bool FindParameterBindingLocation(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, FParameterBindingLocation& OutLocation);

	/** False unless the path stays inside the owner's editable properties and ends on a binding. */
	bool ResolveParameterBindingPath(UObject& Owner, const FPropertyBindingPath& Path, FParameterBindingLocation& OutLocation);

	/** Resolves the location's path again, after anything that may have moved the binding. False when it no longer exists. */
	bool RelocateParameterBinding(FParameterBindingLocation& InOutLocation);

	/** A binding resolved against its owner, shared by reads and edits so both derive the same context. Non-copyable: the context points into it. */
	class FResolvedParameterBinding
	{
	public:
		FResolvedParameterBinding(UObject& InOwner, const FNiagaraParameterBindingInterface& InBinding);
		~FResolvedParameterBinding();
		FResolvedParameterBinding(const FResolvedParameterBinding&) = delete;
		FResolvedParameterBinding& operator=(const FResolvedParameterBinding&) = delete;

		bool IsValid() const
		{
			return Location.Binding != nullptr;
		}

		bool IsEditable() const;

		/** Never the class default object, whose bindings some owners leave uninitialized. */
		const FNiagaraParameterBindingInterface* FindDefault();

		FNiagaraParameterBindingInterface& GetBinding() const
		{
			return *Location.Binding;
		}

		UObject& GetOwner() const
		{
			return *Location.Owner;
		}

		const FParameterBindingLocation& GetLocation() const
		{
			return Location;
		}

		const FNiagaraParameterBindingContext& GetContext() const
		{
			return Context;
		}

		const FVersionedNiagaraEmitterBase& GetEmitter() const
		{
			return Emitter;
		}

	private:
		FParameterBindingLocation Location;
		FVersionedNiagaraEmitterBase Emitter;
		FNiagaraParameterBindingContext Context;
		TStrongObjectPtr<UObject> DefaultOwner;
		TUniquePtr<FStructOnScope> DefaultContainer;
	};

	bool GatherParameterBindingConstraints(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, FNiagaraParameterBindingConstraints& OutConstraints);

	/** The parameters the binding will accept, from the system update graph, the owning emitter's graph and, unless the binding requires a graph reference, the exposed parameters. */
	TArray<FNiagaraVariableBase> GatherParameterBindingCandidates(UObject& Owner, const FNiagaraParameterBindingInterface& Binding);

	/** Same name and base type. A static candidate also matches its non-static form, which is how attribute bindings report it, but a non-static candidate never matches a static request. */
	bool IsMatchingCandidate(const FNiagaraVariableBase& Candidate, const FNiagaraVariableBase& Parameter);

	/** The candidate Parameter matches, which is what a set binds: an exact match if there is one, else the static candidate a non-static request names. */
	bool FindParameterBindingCandidate(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, const FNiagaraVariableBase& Parameter, FNiagaraVariableBase& OutCandidate);
}
