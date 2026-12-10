// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParameterBindings/NiagaraParameterBindingResolver.h"

#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "PropertyAccessCheck.h"
#include "PropertyBindingDataView.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UE::Niagara::ParameterBindings
{

namespace ResolverPrivate
{
	const UScriptStruct* GetContainerStruct(const FProperty& Property)
	{
		if (!Property.HasAnyPropertyFlags(CPF_Edit))
		{
			return nullptr;
		}
		const FStructProperty* StructProperty = CastField<const FStructProperty>(&Property);
		if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(&Property))
		{
			StructProperty = CastField<const FStructProperty>(ArrayProperty->Inner);
		}
		if (StructProperty == nullptr || StructProperty->Struct == nullptr || StructProperty->Struct->IsChildOf(FNiagaraParameterBindingInterface::StaticStruct()))
		{
			return nullptr;
		}
		return StructProperty->Struct;
	}

	void AddLocation(UObject& Owner, const FPropertyBindingPath& Path, TArray<FParameterBindingLocation>& OutLocations)
	{
		FParameterBindingLocation Location;
		if (ResolveParameterBindingPath(Owner, Path, Location))
		{
			OutLocations.Add(MoveTemp(Location));
		}
	}

	void AddContainerBindings(UObject& Owner, const FProperty& Container, const UScriptStruct& ContainerStruct, int32 ContainerIndex, TArray<FParameterBindingLocation>& OutLocations)
	{
		for (TFieldIterator<FProperty> FieldIt(&ContainerStruct); FieldIt; ++FieldIt)
		{
			if (IsParameterBindingProperty(**FieldIt))
			{
				FPropertyBindingPath Path;
				Path.AddPathSegment(Container.GetFName(), ContainerIndex);
				Path.AddPathSegment(FieldIt->GetFName());
				AddLocation(Owner, Path, OutLocations);
				continue;
			}

			// A binding array in the struct, such as a renderer's material parameter list
			const FArrayProperty* BindingArray = CastField<const FArrayProperty>(*FieldIt);
			if (BindingArray == nullptr || BindingArray->Inner == nullptr || !IsParameterBindingProperty(*BindingArray->Inner))
			{
				continue;
			}

			FPropertyBindingPath ArrayPath;
			ArrayPath.AddPathSegment(Container.GetFName(), ContainerIndex);
			ArrayPath.AddPathSegment(BindingArray->GetFName());
			TArray<FPropertyBindingPathIndirection, TInlineAllocator<16>> Indirections;
			if (!ArrayPath.ResolveIndirectionsWithValue(FPropertyBindingDataView(&Owner), Indirections) || Indirections.IsEmpty())
			{
				continue;
			}

			const FScriptArrayHelper ArrayHelper(BindingArray, Indirections.Last().GetPropertyAddress());
			for (int32 Index = 0; Index < ArrayHelper.Num(); ++Index)
			{
				FPropertyBindingPath Path;
				Path.AddPathSegment(Container.GetFName(), ContainerIndex);
				Path.AddPathSegment(BindingArray->GetFName(), Index);
				AddLocation(Owner, Path, OutLocations);
			}
		}
	}

	TStrongObjectPtr<UObject> MakeDefaultOwner(const UObject& Owner)
	{
		// Rooted rather than held by a static strong pointer, which would be released after the object system shuts down.
		static TMap<TWeakObjectPtr<UClass>, TWeakObjectPtr<UObject>> WeakDefaultOwners;
		TWeakObjectPtr<UObject>& WeakDefaultOwner = WeakDefaultOwners.FindOrAdd(Owner.GetClass());
		if (!WeakDefaultOwner.IsValid())
		{
			UObject* NewDefaultOwner = NewObject<UObject>(GetTransientPackage(), Owner.GetClass(), NAME_None, RF_Transient);
			NewDefaultOwner->AddToRoot();
			WeakDefaultOwner = NewDefaultOwner;
		}
		return TStrongObjectPtr<UObject>(WeakDefaultOwner.Get());
	}

	const FVersionedNiagaraEmitterData* GetOwnerEmitterData(const UObject& Owner)
	{
		if (const UNiagaraSimulationStageBase* SimulationStage = Cast<UNiagaraSimulationStageBase>(&Owner))
		{
			return SimulationStage->GetEmitterData();
		}
		if (const UNiagaraRendererProperties* RendererProperties = Cast<UNiagaraRendererProperties>(&Owner))
		{
			return RendererProperties->GetEmitterData();
		}
		return nullptr;
	}

	UNiagaraSystem* ResolveBindingSystem(const UObject& Owner)
	{
		UNiagaraSystem* System = Owner.GetTypedOuter<UNiagaraSystem>();
		if (System == nullptr)
		{
			if (UNiagaraDataInterface* DataInterface = Cast<UNiagaraDataInterface>(const_cast<UObject*>(&Owner)))
			{
				FVersionedNiagaraEmitter Emitter;
				FNiagaraEditorModule::Get().GetTargetSystemAndEmitterForDataInterface(DataInterface, System, Emitter);
			}
		}
		return System;
	}

	void AppendGraphParameterMaps(const UNiagaraGraph* Graph, TArray<FNiagaraParameterMapHistory, TInlineAllocator<2>>& InOutHistories, const FGuid& ExclusiveEmitterHandle = FGuid())
	{
		if (Graph == nullptr)
		{
			return;
		}
		TArray<UNiagaraNodeOutput*> OutputNodes;
		Graph->FindOutputNodes(OutputNodes);
		for (UNiagaraNodeOutput* OutputNode : OutputNodes)
		{
			FNiagaraParameterMapHistoryBuilder Builder;
			if (ExclusiveEmitterHandle.IsValid())
			{
				Builder.ExclusiveEmitterHandle = ExclusiveEmitterHandle;
			}
			Builder.BuildParameterMaps(OutputNode);
			InOutHistories.Append(Builder.Histories);
		}
	}
}

bool IsParameterBindingProperty(const FProperty& Property)
{
	const FStructProperty* StructProperty = CastField<const FStructProperty>(&Property);
	const FArrayProperty* OwnerArray = Property.GetOwner<FArrayProperty>();
	return
		StructProperty != nullptr &&
		StructProperty->Struct != nullptr &&
		StructProperty->Struct->IsChildOf(FNiagaraParameterBindingInterface::StaticStruct()) &&
		(OwnerArray != nullptr ? OwnerArray->HasAnyPropertyFlags(CPF_Edit) : StructProperty->HasAnyPropertyFlags(CPF_Edit));
}

FVersionedNiagaraEmitterBase ResolveBindingEmitter(const UObject& Owner)
{
	if (const UNiagaraSimulationStageBase* SimulationStage = Cast<UNiagaraSimulationStageBase>(&Owner))
	{
		return SimulationStage->GetOuterEmitterBase();
	}
	if (const UNiagaraRendererProperties* RendererProperties = Cast<UNiagaraRendererProperties>(&Owner))
	{
		return RendererProperties->GetOuterEmitterBase();
	}
	if (UNiagaraEmitter* Emitter = Owner.GetTypedOuter<UNiagaraEmitter>())
	{
		return FVersionedNiagaraEmitterBase(Emitter, Emitter->GetExposedVersion().VersionGuid);
	}
	if (UNiagaraDataInterface* DataInterface = Cast<UNiagaraDataInterface>(const_cast<UObject*>(&Owner)))
	{
		UNiagaraSystem* System = nullptr;
		FVersionedNiagaraEmitter Emitter;
		FNiagaraEditorModule::Get().GetTargetSystemAndEmitterForDataInterface(DataInterface, System, Emitter);
		if (Emitter.Emitter != nullptr)
		{
			return FVersionedNiagaraEmitterBase(Emitter.Emitter, Emitter.Version);
		}
	}
	return FVersionedNiagaraEmitterBase();
}

TArray<FParameterBindingLocation> GetParameterBindingLocations(UObject& Owner)
{
	using namespace ResolverPrivate;

	TArray<FParameterBindingLocation> Locations;
	for (TFieldIterator<FProperty> PropertyIt(Owner.GetClass()); PropertyIt; ++PropertyIt)
	{
		const FProperty& Property = **PropertyIt;
		if (IsParameterBindingProperty(Property))
		{
			FPropertyBindingPath Path;
			Path.AddPathSegment(Property.GetFName());
			AddLocation(Owner, Path, Locations);
			continue;
		}

		if (const FArrayProperty* BindingArray = CastField<const FArrayProperty>(&Property); BindingArray != nullptr && BindingArray->Inner != nullptr && IsParameterBindingProperty(*BindingArray->Inner))
		{
			const FScriptArrayHelper ArrayHelper(BindingArray, BindingArray->ContainerPtrToValuePtr<void>(&Owner));
			for (int32 Index = 0; Index < ArrayHelper.Num(); ++Index)
			{
				FPropertyBindingPath Path;
				Path.AddPathSegment(Property.GetFName(), Index);
				AddLocation(Owner, Path, Locations);
			}
			continue;
		}

		const UScriptStruct* ContainerStruct = GetContainerStruct(Property);
		if (ContainerStruct == nullptr)
		{
			continue;
		}

		if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(&Property))
		{
			const FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(&Owner));
			for (int32 Index = 0; Index < ArrayHelper.Num(); ++Index)
			{
				AddContainerBindings(Owner, Property, *ContainerStruct, Index, Locations);
			}
		}
		else
		{
			AddContainerBindings(Owner, Property, *ContainerStruct, INDEX_NONE, Locations);
		}
	}
	return Locations;
}

bool FindParameterBindingLocation(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, FParameterBindingLocation& OutLocation)
{
	for (const FParameterBindingLocation& Location : GetParameterBindingLocations(Owner))
	{
		if (Location.Binding == &Binding)
		{
			OutLocation = Location;
			return true;
		}
	}
	return false;
}

bool ResolveParameterBindingPath(UObject& Owner, const FPropertyBindingPath& Path, FParameterBindingLocation& OutLocation)
{
	TArray<FPropertyBindingPathIndirection, TInlineAllocator<16>> Indirections;
	if (Path.IsPathEmpty() || !Path.ResolveIndirectionsWithValue(FPropertyBindingDataView(&Owner), Indirections) || Indirections.IsEmpty())
	{
		return false;
	}

	for (const FPropertyBindingPathIndirection& Indirection : Indirections)
	{
		const FProperty* Property = Indirection.GetProperty();
		const EPropertyBindingPropertyAccessType AccessType = Indirection.GetAccessType();
		if (Property == nullptr || (AccessType != EPropertyBindingPropertyAccessType::Offset && AccessType != EPropertyBindingPropertyAccessType::IndexArray))
		{
			return false;
		}
		if (Property->GetOwner<FArrayProperty>() == nullptr && !Property->HasAnyPropertyFlags(CPF_Edit))
		{
			return false;
		}
	}

	const FPropertyBindingPathIndirection& Leaf = Indirections.Last();
	const FStructProperty* BindingProperty = CastField<FStructProperty>(Leaf.GetProperty());
	if (BindingProperty == nullptr || !IsParameterBindingProperty(*BindingProperty))
	{
		return false;
	}

	FParameterBindingLocation Location;
	Location.Owner = &Owner;
	Location.Path = Path;
	Location.Binding = static_cast<FNiagaraParameterBindingInterface*>(Leaf.GetMutablePropertyAddress());
	Location.BindingProperty = BindingProperty;
	Location.MemberProperty = const_cast<FProperty*>(Indirections[0].GetProperty());
	Location.ContainerStruct = Cast<UScriptStruct>(Leaf.GetContainerStruct());
	OutLocation = MoveTemp(Location);
	return true;
}

bool RelocateParameterBinding(FParameterBindingLocation& InOutLocation)
{
	return InOutLocation.Owner != nullptr && ResolveParameterBindingPath(*InOutLocation.Owner, InOutLocation.Path, InOutLocation);
}

FResolvedParameterBinding::FResolvedParameterBinding(UObject& InOwner, const FNiagaraParameterBindingInterface& InBinding)
{
	if (InOwner.HasAnyFlags(RF_ClassDefaultObject) || InOwner.GetClass()->HasAnyClassFlags(CLASS_Abstract) || !FindParameterBindingLocation(InOwner, InBinding, Location))
	{
		return;
	}

	Emitter = ResolveBindingEmitter(InOwner);
	Context.Owner = &InOwner;
	Context.Emitter = &Emitter;
	Context.Property = Location.BindingProperty;
	Context.SourceMode = UE::Niagara::ParameterBindings::GetBindingSourceMode(InOwner, *Location.Binding);
}

FResolvedParameterBinding::~FResolvedParameterBinding() = default;

bool FResolvedParameterBinding::IsEditable() const
{
	UObject& Owner = GetOwner();
	if (!Owner.CanEditChange(Location.MemberProperty))
	{
		return false;
	}

	UE::PropertyEditor::FCanSetPropertyContext MemberContext;
	MemberContext.Property = Location.MemberProperty;
	MemberContext.OwnerStruct = Owner.GetClass();
	MemberContext.ContainerMemory = &Owner;
	MemberContext.OwnerObject = &Owner;
	MemberContext.bIgnorePropertyFlags = true;
	if (!UE::PropertyEditor::CheckCanSetProperty(MemberContext).IsAllowed())
	{
		return false;
	}

	if (Location.ContainerStruct == nullptr || Location.BindingProperty == Location.MemberProperty)
	{
		return true;
	}
	UE::PropertyEditor::FCanSetPropertyContext NestedContext;
	NestedContext.Property = Location.BindingProperty;
	NestedContext.OwnerStruct = Location.ContainerStruct;
	NestedContext.ContainerMemory = reinterpret_cast<const uint8*>(Location.Binding) - Location.BindingProperty->GetOffset_ForInternal();
	NestedContext.OwnerObject = &Owner;
	NestedContext.bIgnorePropertyFlags = true;
	return UE::PropertyEditor::CheckCanSetProperty(NestedContext).IsAllowed();
}

const FNiagaraParameterBindingInterface* FResolvedParameterBinding::FindDefault()
{
	if (Location.BindingProperty->GetOwner<FArrayProperty>() != nullptr)
	{
		if (!DefaultContainer.IsValid())
		{
			DefaultContainer = MakeUnique<FStructOnScope>(Location.BindingProperty->Struct);
		}
		return reinterpret_cast<const FNiagaraParameterBindingInterface*>(DefaultContainer->GetStructMemory());
	}
	if (Location.ContainerStruct != nullptr)
	{
		if (!DefaultContainer.IsValid())
		{
			DefaultContainer = MakeUnique<FStructOnScope>(Location.ContainerStruct);
		}
		return Location.BindingProperty->ContainerPtrToValuePtr<FNiagaraParameterBindingInterface>(DefaultContainer->GetStructMemory());
	}
	if (!DefaultOwner.IsValid())
	{
		DefaultOwner = ResolverPrivate::MakeDefaultOwner(GetOwner());
	}
	return Location.BindingProperty->ContainerPtrToValuePtr<FNiagaraParameterBindingInterface>(DefaultOwner.Get());
}

bool GatherParameterBindingConstraints(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, FNiagaraParameterBindingConstraints& OutConstraints)
{
	const FResolvedParameterBinding Resolved(Owner, Binding);
	if (!Resolved.IsValid())
	{
		return false;
	}
	OutConstraints = FNiagaraParameterBindingConstraints();
	Resolved.GetBinding().GatherConstraints(Resolved.GetContext(), OutConstraints);
	return true;
}

TArray<FNiagaraVariableBase> GatherParameterBindingCandidates(UObject& Owner, const FNiagaraParameterBindingInterface& Binding)
{
	using namespace ResolverPrivate;

	TArray<FNiagaraVariableBase> Candidates;
	const FResolvedParameterBinding Resolved(Owner, Binding);
	if (!Resolved.IsValid())
	{
		return Candidates;
	}
	const FNiagaraParameterBindingContext& Context = Resolved.GetContext();
	UNiagaraSystem* System = ResolveBindingSystem(Owner);
	const UNiagaraEmitterBase* Emitter = Resolved.GetEmitter().Emitter;
	FNiagaraParameterBindingConstraints Constraints;
	Binding.GatherConstraints(Context, Constraints);
	const bool bUserParametersOnly = !EnumHasAnyFlags(Constraints.Usage, ~ENiagaraParameterBindingUsage::User);

	TArray<FNiagaraParameterMapHistory, TInlineAllocator<2>> Histories;
	if (!bUserParametersOnly && System != nullptr && System->GetSystemUpdateScript() != nullptr)
	{
		if (const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(System->GetSystemUpdateScript()->GetLatestSource()))
		{
			const FNiagaraEmitterHandle* EmitterHandle = Emitter != nullptr ? System->GetEmitterHandles().FindByPredicate([Emitter](const FNiagaraEmitterHandle& Handle) { return Handle.GetEmitterBase() == Emitter; }) : nullptr;
			AppendGraphParameterMaps(Source->NodeGraph, Histories, EmitterHandle != nullptr ? EmitterHandle->GetId() : FGuid());
		}
	}
	const FVersionedNiagaraEmitterData* EmitterData = bUserParametersOnly ? nullptr : GetOwnerEmitterData(Owner);
	if (const UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr)
	{
		AppendGraphParameterMaps(Source->NodeGraph, Histories);
	}

	const FString EmitterName = Emitter != nullptr ? FString(Emitter->GetUniqueEmitterName()) : FString();

	TSet<FNiagaraVariableBase> Visited;
	TArray<FNiagaraVariableBase> Expanded;
	auto AddCandidates = [&Binding, &Context, &Visited, &Expanded, &Candidates](const FNiagaraVariableBase& AliasedVariable)
	{
		bool bAlreadyVisited = false;
		Visited.Add(AliasedVariable, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			return;
		}
		Expanded.Reset();
		Binding.ExpandCandidateWithContext(AliasedVariable, Context, Expanded);
		for (const FNiagaraVariableBase& Candidate : Expanded)
		{
			if (Binding.IsSupportedParameter(Candidate, Context))
			{
				Candidates.Add(Candidate);
			}
		}
	};

	for (const FNiagaraParameterMapHistory& History : Histories)
	{
		for (const FNiagaraVariable& ResolvedVariable : History.Variables)
		{
			FNiagaraVariableBase AliasedVariable = ResolvedVariable;
			if (!EmitterName.IsEmpty())
			{
				AliasedVariable.ReplaceRootNamespace(EmitterName, FNiagaraConstants::EmitterNamespaceString);
			}
			AddCandidates(AliasedVariable);
		}
	}

	if (System != nullptr && !Constraints.bRequiresGraphReference)
	{
		for (const FNiagaraVariableBase& Variable : System->GetExposedParameters().ReadParameterVariables())
		{
			AddCandidates(Variable);
		}
	}
	return Candidates;
}

bool IsMatchingCandidate(const FNiagaraVariableBase& Candidate, const FNiagaraVariableBase& Parameter)
{
	return
		Candidate.GetName() == Parameter.GetName() &&
		Candidate.GetType().IsSameBaseDefinition(Parameter.GetType()) &&
		(Candidate.GetType().IsStatic() || !Parameter.GetType().IsStatic());
}

bool FindParameterBindingCandidate(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, const FNiagaraVariableBase& Parameter, FNiagaraVariableBase& OutCandidate)
{
	const TArray<FNiagaraVariableBase> Candidates = GatherParameterBindingCandidates(Owner, Binding);
	const FNiagaraVariableBase* Found = Candidates.FindByKey(Parameter);
	if (Found == nullptr)
	{
		Found = Candidates.FindByPredicate([&Parameter](const FNiagaraVariableBase& Candidate) { return IsMatchingCandidate(Candidate, Parameter); });
	}
	if (Found == nullptr)
	{
		return false;
	}
	OutCandidate = *Found;
	return true;
}

}
