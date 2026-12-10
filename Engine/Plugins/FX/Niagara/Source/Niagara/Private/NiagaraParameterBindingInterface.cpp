// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraParameterBindingInterface.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraParameterReferences.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSimulationStageBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraParameterBindingInterface)

#if WITH_EDITORONLY_DATA
namespace NiagaraParameterBindingInterfacePrivate
{
	void ForEachBinding(UObject& Owner, const FVersionedNiagaraEmitterBase& Emitter, TFunctionRef<void(FNiagaraParameterBindingInterface& Binding, const FNiagaraParameterBindingContext& Context)> Operation)
	{
		FNiagaraParameterReferenceWalk::ForEachReference(
			&Owner,
			[&Owner, &Emitter, &Operation](const FNiagaraParameterReference& Reference)
			{
				if (Reference.BindingStruct == nullptr || !Reference.BindingStruct->IsChildOf(FNiagaraParameterBindingInterface::StaticStruct()))
				{
					return;
				}
				FNiagaraParameterBindingInterface& Binding = *static_cast<FNiagaraParameterBindingInterface*>(Reference.Binding);
				FNiagaraParameterBindingContext Context;
				Context.Owner = &Owner;
				Context.Emitter = &Emitter;
				Context.SourceMode = UE::Niagara::ParameterBindings::GetBindingSourceMode(Owner, Binding);
				Operation(Binding, Context);
			}
		);
	}
}

bool FNiagaraParameterBindingConstraints::IsTypeAllowed(const FNiagaraTypeDefinition& TypeDefinition) const
{
	if (AllowedTypeDefinitions.Contains(TypeDefinition))
	{
		return true;
	}

	if (TypeDefinition.IsStatic() && AllowStaticVariables() && AllowedTypeDefinitions.Contains(TypeDefinition.RemoveStaticDef()))
	{
		return true;
	}

	if (UClass* TypeClass = TypeDefinition.GetClass())
	{
		if (TypeClass->IsChildOf(UNiagaraDataInterface::StaticClass()))
		{
			for (UClass* AllowedClass : AllowedDataInterfaces)
			{
				if (AllowedClass != nullptr && TypeClass->IsChildOf(AllowedClass))
				{
					return true;
				}
			}

			for (UClass* AllowedInterface : AllowedInterfaces)
			{
				if (AllowedInterface != nullptr && TypeClass->ImplementsInterface(AllowedInterface))
				{
					return true;
				}
			}
		}
		else
		{
			for (UClass* AllowedClass : AllowedObjects)
			{
				if (AllowedClass != nullptr && TypeClass->IsChildOf(AllowedClass))
				{
					return true;
				}
			}
		}
	}

	return false;
}

bool FNiagaraParameterBindingConstraints::IsNamespaceAllowed(const FNiagaraVariableBase& AliasedParameter) const
{
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString))
	{
		return AllowParticleParameters();
	}
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString))
	{
		return AllowEmitterParameters();
	}
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::SystemNamespaceString))
	{
		return AllowSystemParameters();
	}
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::UserNamespaceString))
	{
		return AllowUserParameters();
	}
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::OutputNamespaceString))
	{
		return AllowOutputParameters();
	}
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::StackContextNamespaceString))
	{
		return AllowStackContextParameters();
	}
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::TransientNamespace.ToString()))
	{
		return AllowTransientParameters();
	}
	return false;
}

bool FNiagaraParameterBindingInterface::IsSupportedParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context) const
{
	FNiagaraParameterBindingConstraints Constraints;
	GatherConstraints(Context, Constraints);
	return Constraints.IsNamespaceAllowed(AliasedParameter) && Constraints.IsTypeAllowed(AliasedParameter.GetType());
}

ENiagaraRendererSourceDataMode UE::Niagara::ParameterBindings::GetBindingSourceMode(const UObject& Owner, const FNiagaraParameterBindingInterface& Binding)
{
	if (const UNiagaraRendererProperties* Renderer = Cast<UNiagaraRendererProperties>(&Owner))
	{
		return Renderer->GetCurrentSourceMode();
	}
	if (const UNiagaraSimulationStageGeneric* Stage = Cast<UNiagaraSimulationStageGeneric>(&Owner))
	{
		if (static_cast<const void*>(&Binding) == static_cast<const void*>(&Stage->ParticleIterationStateBinding))
		{
			return ENiagaraRendererSourceDataMode::Particles;
		}
	}
	return ENiagaraRendererSourceDataMode::Emitter;
}

void UE::Niagara::ParameterBindings::RenameEmitter(UObject& Owner, const FVersionedNiagaraEmitterBase& Emitter)
{
	NiagaraParameterBindingInterfacePrivate::ForEachBinding(Owner, Emitter, [](FNiagaraParameterBindingInterface& Binding, const FNiagaraParameterBindingContext& Context) { Binding.RenameEmitter(Context); });
}

void UE::Niagara::ParameterBindings::RenameParameter(UObject& Owner, const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FVersionedNiagaraEmitterBase& Emitter)
{
	NiagaraParameterBindingInterfacePrivate::ForEachBinding(Owner, Emitter, [&OldParameter, &NewParameter](FNiagaraParameterBindingInterface& Binding, const FNiagaraParameterBindingContext& Context) { Binding.RenameParameter(OldParameter, NewParameter, Context); });
}

void UE::Niagara::ParameterBindings::RemoveParameter(UObject& Owner, const FNiagaraVariableBase& Parameter, const FVersionedNiagaraEmitterBase& Emitter, TFunctionRef<const FNiagaraParameterBindingInterface*(const FNiagaraParameterBindingInterface& Binding)> FindDefault)
{
	NiagaraParameterBindingInterfacePrivate::ForEachBinding(
		Owner,
		Emitter,
		[&Parameter, &FindDefault](FNiagaraParameterBindingInterface& Binding, const FNiagaraParameterBindingContext& Context)
		{
			Binding.RemoveParameter(Parameter, Binding.UsesOwnerDefault() ? FindDefault(Binding) : nullptr, Context);
		}
	);
}
#endif
