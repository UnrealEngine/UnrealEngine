// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiParameterBindings.h"

#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "EditApi/NiagaraEditApiLiterals.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraConstants.h"
#include "NiagaraRendererMaterialParameters.h"
#include "ParameterBindings/NiagaraParameterBindingResolver.h"
#include "StructUtils/InstancedStruct.h"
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

	/** For an object parameter of a subclass of a class the binding takes exactly, why the subclass is refused. */
	FString DescribeSubclassRefusal(const FParameterBindingLocation& Location, const FNiagaraVariableBase& Requested)
	{
		const UClass* RequestedClass = Requested.GetType().GetClass();
		if (RequestedClass == nullptr)
		{
			return FString();
		}
		FNiagaraParameterBindingConstraints Constraints;
		UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Location.Owner, *Location.Binding, Constraints);
		for (const FNiagaraTypeDefinition& Allowed : Constraints.AllowedTypeDefinitions)
		{
			// The bound value is looked up by name and the binding's own type, so a parameter declared as a subclass is never found.
			const UClass* AllowedClass = Allowed.GetClass();
			if (AllowedClass != nullptr && AllowedClass != RequestedClass && RequestedClass->IsChildOf(AllowedClass))
			{
				return FString::Printf(TEXT(" It takes a %s parameter exactly, not a subclass such as %s: declare the parameter as a %s."), *AllowedClass->GetName(), *RequestedClass->GetName(), *AllowedClass->GetName());
			}
		}
		return FString();
	}

	/** Why a binding that takes one value for its whole owner refuses a particle attribute, and for a material parameter what reads one instead. */
	FString DescribeParticleRefusal(const FParameterBindingLocation& Location, const FNiagaraVariableBase& Requested)
	{
		FNiagaraParameterBindingConstraints Constraints;
		UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Location.Owner, *Location.Binding, Constraints);
		if (Constraints.AllowParticleParameters() || !Requested.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString))
		{
			return FString();
		}
		return Location.BindingProperty->Struct->IsChildOf(FNiagaraRendererMaterialParameter::StaticStruct())
			? FString(TEXT(" A material parameter holds one value for the whole renderer, so it cannot read a particle attribute. To vary the material per particle, read it in the material instead: a Particle Color node reads the renderer's color binding, and Dynamic Parameter nodes read its dynamic material bindings."))
			: FString(TEXT(" The binding holds one value for its whole owner, so it cannot read a particle attribute."));
	}

	/** For a binding that takes an ID, how a stack makes one from another type, which modules and custom code cannot write. */
	FString DescribeIdRefusal(const FParameterBindingLocation& Location, const FNiagaraVariableBase& Requested)
	{
		if (Requested.GetType() == FNiagaraTypeDefinition::GetIDDef())
		{
			return FString();
		}
		FNiagaraParameterBindingConstraints Constraints;
		UE::Niagara::ParameterBindings::GatherParameterBindingConstraints(*Location.Owner, *Location.Binding, Constraints);
		return Constraints.AllowedTypeDefinitions.Contains(FNiagaraTypeDefinition::GetIDDef())
			? FString(TEXT(" To make an ID, add a Set Parameters module that writes one, whose value is the MakeNiagaraIDFromInt dynamic input reading an int, and bind that."))
			: FString();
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

	/** The binding as clear_binding would leave it, so the constant read and the one written have the same type. */
	TInstancedStruct<FNiagaraParameterBindingInterface> MakeUnboundCopy(const FParameterBindingLocation& Location)
	{
		TInstancedStruct<FNiagaraParameterBindingInterface> Copy;
		Copy.InitializeAsScriptStruct(Location.BindingProperty->Struct, reinterpret_cast<const uint8*>(Location.Binding));
		FNiagaraParameterBindingInterface& Unbound = Copy.GetMutable();
		if (Unbound.CanClearBoundParameter() && !Unbound.GetAliasedParameter().GetName().IsNone())
		{
			const UE::Niagara::ParameterBindings::FResolvedParameterBinding Resolved(*Location.Owner, *Location.Binding);
			Unbound.ClearBoundParameter(Resolved.GetContext());
		}
		return Copy;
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
	if (!ResolveHandle(Handle, Location))
	{
		return FNiagaraApiVariableDescriptor();
	}
	// An unbound binding keeps a type, such as a material parameter's Vector4f, that says nothing about what it takes
	const FNiagaraVariableBase& Bound = Location.Binding->GetAliasedParameter();
	return Bound.GetName().IsNone() ? FNiagaraApiVariableDescriptor() : FNiagaraApiVariableDescriptor::FromVariable(Bound);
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
			: FString::Printf(TEXT("%s is not a parameter '%s' can bind to; it accepts %s. Available: %s.%s"), *Parameter.ToDisplayString(), *Handle.ToDisplayString(), *DescribeAccepted(Location), *JoinForDisplay(Candidates), *(DescribeParticleRefusal(Location, Requested) + DescribeSubclassRefusal(Location, Requested) + DescribeIdRefusal(Location, Requested))));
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

void UNiagaraEditApiParameterBindings::ClearBinding(const FNiagaraParameterBindingHandle& Handle, bool bShouldTransact)
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	FParameterBindingLocation Location;
	if (!ResolveHandle(Handle, Location))
	{
		return;
	}

	if (!Location.Binding->CanClearBoundParameter())
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' is always bound; use set_binding, or reset_binding for its default."), *Handle.ToDisplayString()));
		return;
	}

	if (!UE::Niagara::AssetOperations::ClearParameterBinding(*Location.Owner, *Location.Binding, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Could not unbind '%s'; it is not editable in the object's current state."), *Handle.ToDisplayString()));
	}
}

FNiagaraApiLiteral UNiagaraEditApiParameterBindings::GetConstant(const FNiagaraParameterBindingHandle& Handle) const
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	FParameterBindingLocation Location;
	if (!ResolveHandle(Handle, Location))
	{
		return FNiagaraApiLiteral();
	}

	const TInstancedStruct<FNiagaraParameterBindingInterface> Unbound = MakeUnboundCopy(Location);
	const FNiagaraParameterBindingInterface& Binding = Unbound.Get();
	// Literals have no static types, and a static constant has the same layout as its value type
	const FNiagaraTypeDefinition ConstantType = Binding.GetConstantTypeDef().RemoveStaticDef();
	if (!Binding.AllowConstantValue() || ConstantType.IsDataInterface())
	{
		return RaiseError<FNiagaraApiLiteral>(FString::Printf(TEXT("'%s' has no constant value; it can only be bound."), *Handle.ToDisplayString()));
	}

	if (ConstantType.IsUObject())
	{
		return FNiagaraApiLiteral(ConstantType, FNiagaraVariant(TObjectPtr<UObject>(Binding.GetConstantObject())));
	}

	const FConstStructView Value = Binding.GetConstantValue();
	if (!Value.IsValid() || Value.GetMemory() == nullptr || Value.GetScriptStruct() != ConstantType.GetScriptStruct())
	{
		return RaiseError<FNiagaraApiLiteral>(FString::Printf(TEXT("'%s' holds no readable %s constant."), *Handle.ToDisplayString(), *FNiagaraApiTypeDescriptor::FromTypeDefinition(ConstantType).ToDisplayString()));
	}
	return FNiagaraApiLiteral(ConstantType, FNiagaraVariant(Value.GetMemory(), Value.GetScriptStruct()->GetStructureSize()));
}

void UNiagaraEditApiParameterBindings::SetConstant(const FNiagaraParameterBindingHandle& Handle, const FNiagaraApiLiteral& Value, bool bShouldTransact)
{
	using namespace NiagaraEditApiParameterBindingsPrivate;

	FParameterBindingLocation Location;
	if (!ResolveHandle(Handle, Location))
	{
		return;
	}

	TInstancedStruct<FNiagaraParameterBindingInterface> Unbound = MakeUnboundCopy(Location);
	FNiagaraParameterBindingInterface& Binding = Unbound.GetMutable();
	const FNiagaraTypeDefinition ConstantType = Binding.GetConstantTypeDef().RemoveStaticDef();
	if (!Binding.AllowConstantValue() || ConstantType.IsDataInterface())
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' has no constant value; it can only be bound."), *Handle.ToDisplayString()));
		return;
	}

	FNiagaraTypeDefinition LiteralType;
	FNiagaraVariant LiteralValue;
	FString Error;
	if (!Value.ToStorage(LiteralType, LiteralValue, Error))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot set '%s': %s"), *Handle.ToDisplayString(), *Error));
		return;
	}

	// Any object literal can carry a texture, so an object constant checks the object rather than the literal's declared type
	const bool bIsObject = ConstantType.IsUObject();
	const bool bTypeMatches = bIsObject ? LiteralType.IsUObject() && !LiteralType.IsDataInterface() : LiteralType == ConstantType;
	if (!bTypeMatches)
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' takes a %s constant, not %s."), *Handle.ToDisplayString(), *UNiagaraEditApiLiterals::DescribeType(ConstantType), *Value.Type.ToDisplayString()));
		return;
	}

	UObject* Object = bIsObject ? LiteralValue.GetUObject().Get() : nullptr;
	const FConstStructView StructValue = bIsObject ? FConstStructView() : FConstStructView(ConstantType.GetScriptStruct(), LiteralValue.GetBytes());

	// Validated on the copy first, so a refused value leaves the binding bound
	const bool bAccepted = bIsObject ? Binding.SetConstantObject(Object) : LiteralValue.GetNumBytes() == ConstantType.GetScriptStruct()->GetStructureSize() && Binding.SetConstantValue(StructValue);
	if (!bAccepted)
	{
		RaiseError<void>(bIsObject
			? FString::Printf(TEXT("'%s' takes a %s constant; '%s' is a %s."), *Handle.ToDisplayString(), *UNiagaraEditApiLiterals::DescribeType(ConstantType), *GetNameSafe(Object), *GetNameSafe(Object != nullptr ? Object->GetClass() : nullptr))
			: FString::Printf(TEXT("'%s' refused the %s value."), *Handle.ToDisplayString(), *Value.Type.ToDisplayString()));
		return;
	}

	const bool bSet = bIsObject
		? UE::Niagara::AssetOperations::SetParameterBindingConstantObject(*Location.Owner, *Location.Binding, Object, bShouldTransact, true)
		: UE::Niagara::AssetOperations::SetParameterBindingConstant(*Location.Owner, *Location.Binding, StructValue, bShouldTransact, true);
	if (!bSet)
	{
		RaiseError<void>(FString::Printf(TEXT("Could not set '%s'; it is not editable in the object's current state."), *Handle.ToDisplayString()));
	}
}
