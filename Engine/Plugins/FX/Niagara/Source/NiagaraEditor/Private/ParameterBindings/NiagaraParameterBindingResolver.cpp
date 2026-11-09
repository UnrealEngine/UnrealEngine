// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParameterBindings/NiagaraParameterBindingResolver.h"

#include "NiagaraConstants.h"
#include "NiagaraEmitter.h"
#include "NiagaraNodeParameterMapBase.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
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
		for (TFieldIterator<FStructProperty> FieldIt(&ContainerStruct); FieldIt; ++FieldIt)
		{
			if (IsParameterBindingProperty(**FieldIt))
			{
				FPropertyBindingPath Path;
				Path.AddPathSegment(Container.GetFName(), ContainerIndex);
				Path.AddPathSegment(FieldIt->GetFName());
				AddLocation(Owner, Path, OutLocations);
			}
		}
	}

	TStrongObjectPtr<UObject> MakeDefaultOwner(const UObject& Owner)
	{
		return TStrongObjectPtr<UObject>(NewObject<UObject>(GetTransientPackage(), Owner.GetClass(), NAME_None, RF_Transient));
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

	void AppendGraphParameterMaps(const UNiagaraGraph* Graph, TArray<FNiagaraParameterMapHistory, TInlineAllocator<2>>& InOutHistories)
	{
		if (Graph != nullptr)
		{
			InOutHistories.Append(UNiagaraNodeParameterMapBase::GetParameterMaps(Graph));
		}
	}
}

bool IsParameterBindingProperty(const FProperty& Property)
{
	const FStructProperty* StructProperty = CastField<const FStructProperty>(&Property);
	return
		StructProperty != nullptr &&
		StructProperty->Struct != nullptr &&
		StructProperty->Struct->IsChildOf(FNiagaraParameterBindingInterface::StaticStruct()) &&
		StructProperty->HasAnyPropertyFlags(CPF_Edit);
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

	if (const UNiagaraRendererProperties* RendererProperties = Cast<UNiagaraRendererProperties>(&InOwner))
	{
		Context.SourceMode = RendererProperties->GetCurrentSourceMode();
	}
	else if (Location.ContainerStruct == nullptr && Location.Binding->SupportsImplicitBindingSource())
	{
		const bool bIsParticleProperty = FindDefault()->GetResolvedParameter().IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString);
		Context.SourceMode = bIsParticleProperty ? ENiagaraRendererSourceDataMode::Particles : ENiagaraRendererSourceDataMode::Emitter;
	}
	else
	{
		Context.SourceMode = ENiagaraRendererSourceDataMode::Emitter;
	}
}

FResolvedParameterBinding::~FResolvedParameterBinding() = default;

bool FResolvedParameterBinding::IsEditable() const
{
	return GetOwner().CanEditChange(Location.MemberProperty);
}

const FNiagaraParameterBindingInterface* FResolvedParameterBinding::FindDefault()
{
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
	UNiagaraSystem* System = Owner.GetTypedOuter<UNiagaraSystem>();

	TArray<FNiagaraParameterMapHistory, TInlineAllocator<2>> Histories;
	if (System != nullptr && System->GetSystemUpdateScript() != nullptr)
	{
		if (const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(System->GetSystemUpdateScript()->GetLatestSource()))
		{
			AppendGraphParameterMaps(Source->NodeGraph, Histories);
		}
	}
	if (const FVersionedNiagaraEmitterData* EmitterData = GetOwnerEmitterData(Owner))
	{
		if (const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(EmitterData->GraphSource))
		{
			AppendGraphParameterMaps(Source->NodeGraph, Histories);
		}
	}

	const UNiagaraEmitter* Emitter = Owner.GetTypedOuter<UNiagaraEmitter>();
	const FString EmitterName = Emitter != nullptr ? Emitter->GetUniqueEmitterName() : FString();

	TSet<FNiagaraVariableBase> Visited;
	for (const FNiagaraParameterMapHistory& History : Histories)
	{
		for (const FNiagaraVariable& ResolvedVariable : History.Variables)
		{
			FNiagaraVariableBase AliasedVariable = ResolvedVariable;
			if (!EmitterName.IsEmpty())
			{
				AliasedVariable.ReplaceRootNamespace(EmitterName, FNiagaraConstants::EmitterNamespaceString);
			}
			bool bAlreadyVisited = false;
			Visited.Add(AliasedVariable, &bAlreadyVisited);
			if (!bAlreadyVisited && Binding.IsSupportedParameter(AliasedVariable, Context))
			{
				Candidates.Add(AliasedVariable);
			}
		}
	}

	FNiagaraParameterBindingConstraints Constraints;
	Binding.GatherConstraints(Context, Constraints);
	if (System != nullptr && !Constraints.bRequiresGraphReference)
	{
		for (const FNiagaraVariableBase& Variable : System->GetExposedParameters().ReadParameterVariables())
		{
			bool bAlreadyVisited = false;
			Visited.Add(Variable, &bAlreadyVisited);
			if (!bAlreadyVisited && Binding.IsSupportedParameter(Variable, Context))
			{
				Candidates.Add(Variable);
			}
		}
	}
	return Candidates;
}

bool IsParameterBindingCandidate(UObject& Owner, const FNiagaraParameterBindingInterface& Binding, const FNiagaraVariableBase& Parameter)
{
	return GatherParameterBindingCandidates(Owner, Binding).Contains(Parameter);
}

}
