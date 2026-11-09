// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiParameterBindings.h"

#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "ParameterBindings/NiagaraParameterBindingResolver.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiParameterBindings)

namespace NiagaraEditApiParameterBindingsPrivate
{
	using UE::Niagara::ParameterBindings::FParameterBindingLocation;
	using UE::Niagara::EditApi::RaiseError;

	FNiagaraParameterBindingHandle ToHandle(const FParameterBindingLocation& Location)
	{
		return FNiagaraParameterBindingHandle(Location.Owner, Location.Path);
	}

	bool ResolveHandle(const FNiagaraParameterBindingHandle& Handle, FParameterBindingLocation& OutLocation)
	{
		UObject* Owner = Handle.Owner;
		if (Owner == nullptr)
		{
			RaiseError<void>(TEXT("The binding handle has no owner. Get handles from parameter_bindings.get_bindings."));
			return false;
		}

		if (UE::Niagara::ParameterBindings::ResolveParameterBindingPath(*Owner, Handle.Path, OutLocation))
		{
			return true;
		}

		TArray<FString> Available;
		for (const FParameterBindingLocation& Location : UE::Niagara::ParameterBindings::GetParameterBindingLocations(*Owner))
		{
			Available.Add(Location.ToDisplayString());
		}
		RaiseError<void>(Available.Num() > 0
			? FString::Printf(TEXT("'%s' is not a parameter binding on '%s'. Its bindings are: %s."), *Handle.ToDisplayString(), *Owner->GetClass()->GetName(), *FString::Join(Available, TEXT(", ")))
			: FString::Printf(TEXT("'%s' has no parameter bindings."), *Owner->GetClass()->GetName()));
		return false;
	}

	FString DescribeAccepted(const FParameterBindingLocation& Location)
	{
		FNiagaraParameterBindingConstraints Constraints;
		UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Location.Owner, *Location.Binding, Constraints);

		TArray<FString> Types;
		for (const FNiagaraTypeDefinition& TypeDef : Constraints.AllowedTypeDefinitions)
		{
			Types.Add(FNiagaraApiTypeDescriptor::FromTypeDefinition(TypeDef).ToDisplayString());
		}
		for (const UClass* Class : Constraints.AllowedDataInterfaces)
		{
			Types.Add(GetNameSafe(Class));
		}
		for (const UClass* Class : Constraints.AllowedObjects)
		{
			Types.Add(GetNameSafe(Class));
		}

		const TPair<bool, const TCHAR*> NamespaceFlags[] =
		{
			{ Constraints.AllowUserParameters(), TEXT("User") },
			{ Constraints.AllowSystemParameters(), TEXT("System") },
			{ Constraints.AllowEmitterParameters(), TEXT("Emitter") },
			{ Constraints.AllowParticleParameters(), TEXT("Particles") },
			{ Constraints.AllowOutputParameters(), TEXT("Output") },
			{ Constraints.AllowTransientParameters(), TEXT("Transient") },
			{ Constraints.AllowStackContextParameters(), TEXT("StackContext") },
		};
		TArray<FString> Namespaces;
		for (const TPair<bool, const TCHAR*>& NamespaceFlag : NamespaceFlags)
		{
			if (NamespaceFlag.Key)
			{
				Namespaces.Add(NamespaceFlag.Value);
			}
		}

		return FString::Printf(TEXT("%s in %s"),
			Types.Num() > 0 ? *FString::Join(Types, TEXT(" or ")) : TEXT("no type"),
			Namespaces.Num() > 0 ? *FString::Join(Namespaces, TEXT(", ")) : TEXT("no namespace"));
	}

	FString JoinForDisplay(TConstArrayView<FNiagaraVariableBase> Variables)
	{
		TArray<FString> Parts;
		for (const FNiagaraVariableBase& Variable : Variables)
		{
			Parts.Add(FNiagaraApiVariableDescriptor::FromVariable(Variable).ToDisplayString());
		}
		return Parts.Num() > 0 ? FString::Join(Parts, TEXT(", ")) : FString(TEXT("none in this system"));
	}
}

TArray<FNiagaraParameterBindingHandle> UNiagaraEditApiParameterBindings::GetBindings(UObject* Owner) const
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	TArray<FNiagaraParameterBindingHandle> Handles;
	if (Owner == nullptr)
	{
		RaiseError<void>(TEXT("No object was given."));
		return Handles;
	}
	for (const FParameterBindingLocation& Location : UE::Niagara::ParameterBindings::GetParameterBindingLocations(*Owner))
	{
		Handles.Add(ToHandle(Location));
	}
	return Handles;
}

FNiagaraApiVariableDescriptor UNiagaraEditApiParameterBindings::GetBinding(const FNiagaraParameterBindingHandle& Handle) const
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	FParameterBindingLocation Location;
	return ResolveHandle(Handle, Location) ? FNiagaraApiVariableDescriptor::FromVariable(Location.Binding->GetAliasedParameter()) : FNiagaraApiVariableDescriptor();
}

TArray<FNiagaraApiVariableDescriptor> UNiagaraEditApiParameterBindings::GetCandidates(const FNiagaraParameterBindingHandle& Handle) const
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	TArray<FNiagaraApiVariableDescriptor> Descriptors;
	FParameterBindingLocation Location;
	if (ResolveHandle(Handle, Location))
	{
		for (const FNiagaraVariableBase& Candidate : UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*Location.Owner, *Location.Binding))
		{
			Descriptors.Add(FNiagaraApiVariableDescriptor::FromVariable(Candidate));
		}
	}
	return Descriptors;
}

void UNiagaraEditApiParameterBindings::SetBinding(const FNiagaraParameterBindingHandle& Handle, const FNiagaraApiVariableDescriptor& Parameter, bool bShouldTransact)
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	FParameterBindingLocation Location;
	if (!ResolveHandle(Handle, Location))
	{
		return;
	}

	FNiagaraVariableBase Requested;
	FString Error;
	if (!Parameter.ToVariable(Requested, Error))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot bind '%s' to '%s': %s"), *Handle.ToDisplayString(), *Parameter.Name.ToString(), *Error));
		return;
	}

	const TArray<FNiagaraVariableBase> Candidates = UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*Location.Owner, *Location.Binding);
	if (!Candidates.ContainsByPredicate([&Requested](const FNiagaraVariableBase& Candidate) { return UE::Niagara::ParameterBindings::IsMatchingCandidate(Candidate, Requested); }))
	{
		const FNiagaraVariableBase* SameName = Candidates.FindByPredicate([&Requested](const FNiagaraVariableBase& Candidate) { return Candidate.GetName() == Requested.GetName(); });
		RaiseError<void>(SameName != nullptr
			? FString::Printf(TEXT("'%s' is a candidate for '%s' only as %s, not %s."), *Parameter.Name.ToString(), *Handle.ToDisplayString(), *FNiagaraApiTypeDescriptor::FromTypeDefinition(SameName->GetType()).ToDisplayString(), *Parameter.Type.ToDisplayString())
			: FString::Printf(TEXT("%s is not a parameter '%s' can bind to; it accepts %s. Available: %s."), *Parameter.ToDisplayString(), *Handle.ToDisplayString(), *DescribeAccepted(Location), *JoinForDisplay(Candidates)));
		return;
	}

	if (!UE::Niagara::AssetOperations::SetParameterBinding(*Location.Owner, *Location.Binding, Requested, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Could not set '%s'; it is not editable in the object's current state."), *Handle.ToDisplayString()));
	}
}

void UNiagaraEditApiParameterBindings::ResetBinding(const FNiagaraParameterBindingHandle& Handle, bool bShouldTransact)
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	FParameterBindingLocation Location;
	if (!ResolveHandle(Handle, Location))
	{
		return;
	}

	if (!UE::Niagara::AssetOperations::ResetParameterBinding(*Location.Owner, *Location.Binding, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Could not reset '%s'; it is not editable in the object's current state, or this binding kind has no default to restore."), *Handle.ToDisplayString()));
	}
}
