// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraParameterBindingInterface.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraParameterBindingInterface)

#if WITH_EDITORONLY_DATA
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
#endif
