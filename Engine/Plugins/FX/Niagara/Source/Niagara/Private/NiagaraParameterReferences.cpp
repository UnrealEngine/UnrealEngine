// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraParameterReferences.h"

#if WITH_EDITORONLY_DATA

#include "Containers/Set.h"
#include "NiagaraCommon.h"
#include "NiagaraParameterBinding.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessExpression.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

namespace NiagaraParameterReferencesPrivate
{
	struct FWalkState
	{
		FNiagaraParameterReferenceWalk::FVisitor Visitor;
		FNiagaraParameterReferenceWalkOptions Options;
		const UObject* Root = nullptr;
		TSet<const UObject*> VisitedObjects;
	};

	void WalkStruct(FWalkState& State, const UStruct* Struct, void* Container, UObject* Owner);
	void WalkProperty(FWalkState& State, const FProperty* Property, void* ValuePtr, UObject* Owner);

	void Visit(FWalkState& State, FNiagaraParameterReference& Reference, const FNiagaraVariableBase& Parameter, ENiagaraParameterBindingKind Kind)
	{
		Reference.Parameter = Parameter;
		Reference.Kind = Kind;
		State.Visitor(Reference);
	}

	/** @return True when the struct was a binding, meaning its members should not be descended into. */
	bool TryVisitBinding(FWalkState& State, const UScriptStruct* Struct, void* ValuePtr, UObject* Owner)
	{
		FNiagaraParameterReference Reference;
		Reference.Owner = Owner;
		Reference.Binding = ValuePtr;
		Reference.BindingStruct = Struct;

		if (Struct->IsChildOf(FNiagaraParameterBinding::StaticStruct()))
		{
			const FNiagaraParameterBinding* Binding = static_cast<const FNiagaraParameterBinding*>(ValuePtr);
			Reference.AliasedParameter = Binding->AliasedParameter;
			Visit(State, Reference, Binding->ResolvedParameter, ENiagaraParameterBindingKind::ParameterBinding);
			return true;
		}

		if (Struct->IsChildOf(FNiagaraUserParameterBinding::StaticStruct()))
		{
			const FNiagaraUserParameterBinding* Binding = static_cast<const FNiagaraUserParameterBinding*>(ValuePtr);
			Visit(State, Reference, Binding->Parameter, ENiagaraParameterBindingKind::UserParameterBinding);
			return true;
		}

		if (Struct->IsChildOf(FNiagaraVariableAttributeBinding::StaticStruct()))
		{
			const FNiagaraVariableAttributeBinding* Binding = static_cast<const FNiagaraVariableAttributeBinding*>(ValuePtr);
			Visit(State, Reference, Binding->GetParamMapBindableVariable(), ENiagaraParameterBindingKind::VariableAttributeBinding);
			return true;
		}

		if (Struct->IsChildOf(FNiagaraMaterialAttributeBinding::StaticStruct()))
		{
			const FNiagaraMaterialAttributeBinding* Binding = static_cast<const FNiagaraMaterialAttributeBinding*>(ValuePtr);
			Visit(State, Reference, Binding->GetParamMapBindableVariable(), ENiagaraParameterBindingKind::MaterialAttributeBinding);
			if (Binding->NiagaraChildVariable.IsValid())
			{
				Visit(State, Reference, Binding->NiagaraChildVariable, ENiagaraParameterBindingKind::MaterialAttributeBinding);
			}
			return true;
		}

		if (Struct->IsChildOf(FNiagaraVariableDataInterfaceBinding::StaticStruct()))
		{
			const FNiagaraVariableDataInterfaceBinding* Binding = static_cast<const FNiagaraVariableDataInterfaceBinding*>(ValuePtr);
			Visit(State, Reference, Binding->BoundVariable, ENiagaraParameterBindingKind::VariableDataInterfaceBinding);
			return true;
		}

		if (Struct->IsChildOf(FNiagaraParameterBindingInterface::StaticStruct()))
		{
			const FNiagaraParameterBindingInterface* Binding = static_cast<const FNiagaraParameterBindingInterface*>(ValuePtr);
			Reference.AliasedParameter = Binding->GetReferencedAliasedParameter();
			Visit(State, Reference, Binding->GetResolvedParameter(), ENiagaraParameterBindingKind::BindingInterface);
			return true;
		}

		if (Struct->IsChildOf(FNiagaraScriptVariableBinding::StaticStruct()))
		{
			const FNiagaraScriptVariableBinding* Binding = static_cast<const FNiagaraScriptVariableBinding*>(ValuePtr);
			Visit(State, Reference, FNiagaraVariableBase(FNiagaraTypeDefinition(), Binding->GetName()), ENiagaraParameterBindingKind::ScriptVariableBinding);
			return true;
		}

		// The stored binding can be left over from an earlier mode, so the mode decides, not its validity.
		auto VisitDistribution = [&State, &Reference](ENiagaraDistributionMode Mode, const FNiagaraVariableBase& ParameterBinding, const FInstancedStruct& ParameterExpression)
		{
			if (Mode == ENiagaraDistributionMode::Binding)
			{
				Visit(State, Reference, ParameterBinding, ENiagaraParameterBindingKind::Distribution);
			}
			else if (Mode == ENiagaraDistributionMode::Expression)
			{
				FNiagaraStatelessExpression::ForEachBinding(
					ParameterExpression,
					[&State, &Reference](const FNiagaraVariableBase& Parameter)
					{
						Visit(State, Reference, Parameter, ENiagaraParameterBindingKind::DistributionExpression);
					}
				);
			}
		};

		if (Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
		{
			const FNiagaraDistributionBase* Distribution = static_cast<const FNiagaraDistributionBase*>(ValuePtr);
			VisitDistribution(Distribution->Mode, Distribution->ParameterBinding, Distribution->ParameterExpression);
			return true;
		}

		// FNiagaraDistributionRangeInt does not share FNiagaraDistributionBase's hierarchy.
		if (Struct->IsChildOf(FNiagaraDistributionRangeInt::StaticStruct()))
		{
			const FNiagaraDistributionRangeInt* Distribution = static_cast<const FNiagaraDistributionRangeInt*>(ValuePtr);
			VisitDistribution(Distribution->Mode, Distribution->ParameterBinding, Distribution->ParameterExpression);
			return true;
		}

		return false;
	}

	void WalkProperty(FWalkState& State, const FProperty* Property, void* ValuePtr, UObject* Owner)
	{
		if (const FStructProperty* StructProperty = CastField<const FStructProperty>(Property))
		{
			if (StructProperty->Struct == nullptr)
			{
				return;
			}

			if (StructProperty->Struct == FInstancedStruct::StaticStruct())
			{
				FInstancedStruct* InstancedStruct = static_cast<FInstancedStruct*>(ValuePtr);
				if (const UScriptStruct* InnerStruct = InstancedStruct->GetScriptStruct())
				{
					WalkStruct(State, InnerStruct, InstancedStruct->GetMutableMemory(), Owner);
				}
				return;
			}

			if (!TryVisitBinding(State, StructProperty->Struct, ValuePtr, Owner))
			{
				WalkStruct(State, StructProperty->Struct, ValuePtr, Owner);
			}
			return;
		}

		if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(Property))
		{
			FScriptArrayHelper ArrayHelper(ArrayProperty, ValuePtr);
			for (int32 Index = 0; Index < ArrayHelper.Num(); ++Index)
			{
				WalkProperty(State, ArrayProperty->Inner, ArrayHelper.GetRawPtr(Index), Owner);
			}
			return;
		}

		if (const FSetProperty* SetProperty = CastField<const FSetProperty>(Property))
		{
			FScriptSetHelper SetHelper(SetProperty, ValuePtr);
			for (int32 Index = 0; Index < SetHelper.GetMaxIndex(); ++Index)
			{
				if (SetHelper.IsValidIndex(Index))
				{
					WalkProperty(State, SetProperty->ElementProp, SetHelper.GetElementPtr(Index), Owner);
				}
			}
			return;
		}

		if (const FMapProperty* MapProperty = CastField<const FMapProperty>(Property))
		{
			FScriptMapHelper MapHelper(MapProperty, ValuePtr);
			for (int32 Index = 0; Index < MapHelper.GetMaxIndex(); ++Index)
			{
				if (MapHelper.IsValidIndex(Index))
				{
					WalkProperty(State, MapProperty->KeyProp, MapHelper.GetKeyPtr(Index), Owner);
					WalkProperty(State, MapProperty->ValueProp, MapHelper.GetValuePtr(Index), Owner);
				}
			}
			return;
		}

		if (const FOptionalProperty* OptionalProperty = CastField<const FOptionalProperty>(Property))
		{
			if (void* InnerValuePtr = OptionalProperty->GetValuePointerForReadOrReplaceIfSet(ValuePtr))
			{
				WalkProperty(State, OptionalProperty->GetValueProperty(), InnerValuePtr, Owner);
			}
			return;
		}

		if (State.Options.bFollowSubObjects)
		{
			if (const FObjectPropertyBase* ObjectProperty = CastField<const FObjectPropertyBase>(Property))
			{
				UObject* Value = ObjectProperty->GetObjectPropertyValue(ValuePtr);
				if (Value != nullptr && Value->IsIn(State.Root) && !State.VisitedObjects.Contains(Value))
				{
					State.VisitedObjects.Add(Value);
					WalkStruct(State, Value->GetClass(), Value, Value);
				}
			}
		}
	}

	void WalkStruct(FWalkState& State, const UStruct* Struct, void* Container, UObject* Owner)
	{
		if (Struct == nullptr || Container == nullptr)
		{
			return;
		}

		for (TFieldIterator<FProperty> PropertyIt(Struct); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			for (int32 ArrayIndex = 0; ArrayIndex < Property->ArrayDim; ++ArrayIndex)
			{
				WalkProperty(State, Property, Property->ContainerPtrToValuePtr<void>(Container, ArrayIndex), Owner);
			}
		}
	}
}

void FNiagaraParameterReferenceWalk::ForEachReference(UObject* Object, FVisitor Visitor, const FNiagaraParameterReferenceWalkOptions& Options)
{
	using namespace NiagaraParameterReferencesPrivate;

	if (Object == nullptr)
	{
		return;
	}

	FWalkState State{ Visitor, Options, Object };
	State.VisitedObjects.Add(Object);

	WalkStruct(State, Object->GetClass(), Object, Object);
}

void FNiagaraParameterReferenceWalk::ForEachReference(const UStruct* Struct, const void* Container, FVisitor Visitor, const FNiagaraParameterReferenceWalkOptions& Options)
{
	using namespace NiagaraParameterReferencesPrivate;

	// Single place the constness is dropped; the walk only reads.
	FWalkState State{ Visitor, Options, nullptr };

	WalkStruct(State, Struct, const_cast<void*>(Container), nullptr);
}

#endif // WITH_EDITORONLY_DATA
