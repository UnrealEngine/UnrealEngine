// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"

#include "AssetOperations/NiagaraStatelessAssetOperations.h"
#include "NiagaraConstants.h"
#include "NiagaraEmitter.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "ParameterBindings/NiagaraParameterBindingResolver.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "NiagaraParameterBindingAssetOperations"

namespace UE::Niagara::AssetOperations
{

FOnParameterBindingChanged& OnParameterBindingChanged()
{
	static FOnParameterBindingChanged Delegate;
	return Delegate;
}

namespace ParameterBindingPrivate
{
	using UE::Niagara::ParameterBindings::FResolvedParameterBinding;

	class FWorkingCopy
	{
	public:
		explicit FWorkingCopy(const FResolvedParameterBinding& Resolved)
			: Struct(Resolved.GetLocation().BindingProperty->Struct)
		{
			Edited.InitializeAsScriptStruct(Struct, reinterpret_cast<const uint8*>(&Resolved.GetBinding()));
			Original.InitializeAsScriptStruct(Struct, reinterpret_cast<const uint8*>(&Resolved.GetBinding()));
		}

		FNiagaraParameterBindingInterface& Get()
		{
			return Edited.GetMutable();
		}

		bool IsUnchanged(const FResolvedParameterBinding& Resolved) const
		{
			return Struct->CompareScriptStruct(Edited.GetMemory(), &Resolved.GetBinding(), PPF_None);
		}

		bool Commit(const FResolvedParameterBinding& Resolved, const FText& TransactionText, bool bShouldTransact)
		{
			UE::Niagara::ParameterBindings::FParameterBindingLocation Location = Resolved.GetLocation();
			UObject& Owner = Resolved.GetOwner();
			const FScopedTransaction Transaction(TransactionText, bShouldTransact);
			Owner.Modify();
			Owner.PreEditChange(Location.MemberProperty);

			FPropertyChangedEvent PropertyChangedEvent(const_cast<FStructProperty*>(Location.BindingProperty), EPropertyChangeType::ValueSet);
			PropertyChangedEvent.SetActiveMemberProperty(Location.MemberProperty);
			// Modify and PreEditChange broadcast to listeners that can reallocate or reorder the containing array, so find the binding again and refuse a different element at its index.
			if (!UE::Niagara::ParameterBindings::RelocateParameterBinding(Location) || !Struct->CompareScriptStruct(Original.GetMemory(), Location.Binding, PPF_None))
			{
				// Not cancelled: a nested cancel drops the whole enclosing transaction (UTransBuffer::Cancel), and the owner is already modified.
				Owner.PostEditChangeProperty(PropertyChangedEvent);
				return false;
			}
			Struct->CopyScriptStruct(Location.Binding, Edited.GetMemory());
			Owner.PostEditChangeProperty(PropertyChangedEvent);
			OnParameterBindingChanged().Broadcast(Owner);
			if (UNiagaraStatelessEmitter* StatelessEmitter = Owner.GetTypedOuter<UNiagaraStatelessEmitter>())
			{
				FinishStatelessEmitterChange(*StatelessEmitter);
			}
			return true;
		}

	private:
		UScriptStruct* Struct = nullptr;
		TInstancedStruct<FNiagaraParameterBindingInterface> Edited;
		TInstancedStruct<FNiagaraParameterBindingInterface> Original;
	};

	bool IsAcceptableResult(const FResolvedParameterBinding& Resolved, const FNiagaraParameterBindingInterface& Result, bool bIsReset = false, const FNiagaraParameterBindingInterface* RestoredDefault = nullptr)
	{
		const FNiagaraParameterBindingInterface& Live = Resolved.GetBinding();
		const FNiagaraVariableBase Stored = Result.GetAliasedParameter();
		if (bIsReset && Result.IsBindingAtDefault(RestoredDefault, Resolved.GetContext()))
		{
			return true;
		}
		if (Live.GetAliasedParameter().GetType().IsValid() && !Stored.GetType().IsValid())
		{
			return false;
		}
		return Stored.GetName().IsNone() || Live.IsSupportedParameter(Stored, Resolved.GetContext());
	}

	/** True when the working copy is left unbound, or is a binding kind that is always bound. */
	bool UnbindForConstant(const FResolvedParameterBinding& Resolved, FNiagaraParameterBindingInterface& Result)
	{
		if (Result.GetAliasedParameter().GetName().IsNone() || !Result.CanClearBoundParameter())
		{
			return true;
		}
		return Result.ClearBoundParameter(Resolved.GetContext()) && Result.GetAliasedParameter().GetName().IsNone();
	}

	FNiagaraVariableBase ResolveParameter(const FNiagaraVariableBase& Parameter, const FVersionedNiagaraEmitterBase& Emitter)
	{
		FNiagaraVariableBase Resolved = Parameter;
		if (Emitter.Emitter != nullptr)
		{
			Resolved.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, Emitter.Emitter->GetUniqueEmitterName());
		}
		return Resolved;
	}
}

bool CanSetParameterBinding(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, const FNiagaraVariableBase& Parameter)
{
	const ParameterBindings::FResolvedParameterBinding Resolved(Owner, Binding);
	FNiagaraVariableBase Candidate;
	return Resolved.IsValid() && Resolved.IsEditable() && ParameterBindings::FindParameterBindingCandidate(Owner, Binding, Parameter, Candidate) && Resolved.GetBinding().IsSupportedParameter(Candidate, Resolved.GetContext());
}

bool SetParameterBinding(UObject& Owner, FNiagaraParameterBindingInterface& Binding, const FNiagaraVariableBase& Parameter, bool bShouldTransact)
{
	using namespace ParameterBindingPrivate;

	const FResolvedParameterBinding Resolved(Owner, Binding);
	FNiagaraVariableBase Candidate;
	if (!Resolved.IsValid() || !Resolved.IsEditable() || !ParameterBindings::FindParameterBindingCandidate(Owner, Binding, Parameter, Candidate) || !Resolved.GetBinding().IsSupportedParameter(Candidate, Resolved.GetContext()))
	{
		return false;
	}

	FWorkingCopy WorkingCopy(Resolved);
	FNiagaraParameterBindingInterface& Result = WorkingCopy.Get();
	if (!Result.SetBoundParameter(Candidate, ResolveParameter(Candidate, Resolved.GetEmitter()), Resolved.GetContext()))
	{
		return false;
	}

	if (Result.GetAliasedParameter().GetName().IsNone() || !IsAcceptableResult(Resolved, Result))
	{
		return false;
	}

	if (WorkingCopy.IsUnchanged(Resolved))
	{
		return true;
	}

	return WorkingCopy.Commit(Resolved, FText::Format(LOCTEXT("SetParameterBinding", "Bind {0} to {1}"), FText::FromString(Resolved.GetLocation().ToDisplayString()), FText::FromName(Parameter.GetName())), bShouldTransact);
}

bool IsParameterBindingAtDefault(UObject& Owner, const FNiagaraParameterBindingInterface& Binding)
{
	ParameterBindings::FResolvedParameterBinding Resolved(Owner, Binding);
	return Resolved.IsValid() && Resolved.GetBinding().IsBindingAtDefault(Resolved.GetBinding().UsesOwnerDefault() ? Resolved.FindDefault() : nullptr, Resolved.GetContext());
}

bool ResetParameterBinding(UObject& Owner, FNiagaraParameterBindingInterface& Binding, bool bShouldTransact)
{
	using namespace ParameterBindingPrivate;

	FResolvedParameterBinding Resolved(Owner, Binding);
	if (!Resolved.IsValid() || !Resolved.IsEditable())
	{
		return false;
	}

	const FNiagaraParameterBindingInterface* Default = Resolved.GetBinding().UsesOwnerDefault() ? Resolved.FindDefault() : nullptr;
	FWorkingCopy WorkingCopy(Resolved);
	FNiagaraParameterBindingInterface& Result = WorkingCopy.Get();
	if (!Result.ResetBindingToDefault(Default, Resolved.GetContext()) || !IsAcceptableResult(Resolved, Result, true, Default))
	{
		return false;
	}

	if (WorkingCopy.IsUnchanged(Resolved))
	{
		return true;
	}

	return WorkingCopy.Commit(Resolved, FText::Format(LOCTEXT("ResetParameterBinding", "Reset {0}"), FText::FromString(Resolved.GetLocation().ToDisplayString())), bShouldTransact);
}

bool ClearParameterBinding(UObject& Owner, FNiagaraParameterBindingInterface& Binding, bool bShouldTransact)
{
	using namespace ParameterBindingPrivate;

	const FResolvedParameterBinding Resolved(Owner, Binding);
	if (!Resolved.IsValid() || !Resolved.IsEditable() || !Resolved.GetBinding().CanClearBoundParameter())
	{
		return false;
	}

	FWorkingCopy WorkingCopy(Resolved);
	FNiagaraParameterBindingInterface& Result = WorkingCopy.Get();
	if (!Result.ClearBoundParameter(Resolved.GetContext()) || !Result.GetAliasedParameter().GetName().IsNone())
	{
		return false;
	}

	if (WorkingCopy.IsUnchanged(Resolved))
	{
		return true;
	}

	return WorkingCopy.Commit(Resolved, FText::Format(LOCTEXT("ClearParameterBinding", "Unbind {0}"), FText::FromString(Resolved.GetLocation().ToDisplayString())), bShouldTransact);
}

bool SetParameterBindingConstant(UObject& Owner, FNiagaraParameterBindingInterface& Binding, FConstStructView Value, bool bShouldTransact, bool bUnbind)
{
	using namespace ParameterBindingPrivate;

	const FResolvedParameterBinding Resolved(Owner, Binding);
	if (!Resolved.IsValid() || !Resolved.IsEditable() || !Resolved.GetBinding().AllowConstantValue())
	{
		return false;
	}

	FWorkingCopy WorkingCopy(Resolved);
	FNiagaraParameterBindingInterface& Result = WorkingCopy.Get();
	if ((bUnbind && !UnbindForConstant(Resolved, Result)) || !Result.SetConstantValue(Value))
	{
		return false;
	}

	if (WorkingCopy.IsUnchanged(Resolved))
	{
		return true;
	}

	return WorkingCopy.Commit(Resolved, FText::Format(LOCTEXT("SetParameterBindingConstant", "Set {0} value"), FText::FromString(Resolved.GetLocation().ToDisplayString())), bShouldTransact);
}

bool SetParameterBindingConstantObject(UObject& Owner, FNiagaraParameterBindingInterface& Binding, UObject* Object, bool bShouldTransact, bool bUnbind)
{
	using namespace ParameterBindingPrivate;

	const FResolvedParameterBinding Resolved(Owner, Binding);
	if (!Resolved.IsValid() || !Resolved.IsEditable() || !Resolved.GetBinding().AllowConstantValue())
	{
		return false;
	}

	FWorkingCopy WorkingCopy(Resolved);
	FNiagaraParameterBindingInterface& Result = WorkingCopy.Get();
	if ((bUnbind && !UnbindForConstant(Resolved, Result)) || !Result.SetConstantObject(Object))
	{
		return false;
	}

	if (WorkingCopy.IsUnchanged(Resolved))
	{
		return true;
	}

	return WorkingCopy.Commit(Resolved, FText::Format(LOCTEXT("SetParameterBindingConstantObject", "Set {0} object"), FText::FromString(Resolved.GetLocation().ToDisplayString())), bShouldTransact);
}

}

#undef LOCTEXT_NAMESPACE
