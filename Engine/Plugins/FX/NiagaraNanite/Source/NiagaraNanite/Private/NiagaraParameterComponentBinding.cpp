// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraParameterComponentBinding.h"
#include "NiagaraConstants.h"
#include "NiagaraEmitterBase.h"
#include "NiagaraTypes.h"

#if WITH_EDITORONLY_DATA
namespace NiagaraParameterComponentBindingPrivate
{
	const TCHAR* GetComponentNames(const FNiagaraTypeDefinition& TypeDef)
	{
		if (TypeDef == FNiagaraTypeDefinition::GetFloatDef())
		{
			return TEXT("");
		}
		if (TypeDef == FNiagaraTypeDefinition::GetVec2Def())
		{
			return TEXT("XY");
		}
		if (TypeDef == FNiagaraTypeDefinition::GetVec3Def() || TypeDef == FNiagaraTypeDefinition::GetPositionDef())
		{
			return TEXT("XYZ");
		}
		if (TypeDef == FNiagaraTypeDefinition::GetVec4Def() || TypeDef == FNiagaraTypeDefinition::GetQuatDef())
		{
			return TEXT("XYZW");
		}
		if (TypeDef == FNiagaraTypeDefinition::GetColorDef())
		{
			return TEXT("RGBA");
		}
		return nullptr;
	}

	FName AppendComponent(FName BaseName, TCHAR Component)
	{
		FNameBuilder Builder(BaseName);
		Builder.AppendChar('.');
		Builder.AppendChar(Component);
		return FName(Builder.ToView());
	}

	FString GetEmitterName(const FNiagaraParameterBindingContext& Context)
	{
		return Context.Emitter != nullptr && Context.Emitter->Emitter != nullptr ? Context.Emitter->Emitter->GetUniqueEmitterName() : FString();
	}

	bool SplitComponent(FName DisplayName, const TCHAR* ComponentNames, FName& OutBaseName, int32& OutComponent)
	{
		if (*ComponentNames == TEXT('\0'))
		{
			OutBaseName = DisplayName;
			OutComponent = 0;
			return true;
		}
		const FNameBuilder Builder(DisplayName);
		const FStringView View = Builder.ToView();
		const TCHAR* Found = View.Len() > 2 && View[View.Len() - 2] == TEXT('.') ? FCString::Strchr(ComponentNames, View[View.Len() - 1]) : nullptr;
		if (Found == nullptr)
		{
			return false;
		}
		OutBaseName = FName(View.LeftChop(2));
		OutComponent = UE_PTRDIFF_TO_INT32(Found - ComponentNames);
		return true;
	}
}

void FNiagaraParameterComponentBinding::GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const
{
	OutConstraints.Usage = ENiagaraParameterBindingUsage::All & ~ENiagaraParameterBindingUsage::StaticVariable;
	OutConstraints.AllowedTypeDefinitions =
	{
		FNiagaraTypeDefinition::GetFloatDef(),
		FNiagaraTypeDefinition::GetVec2Def(),
		FNiagaraTypeDefinition::GetVec3Def(),
		FNiagaraTypeDefinition::GetVec4Def(),
		FNiagaraTypeDefinition::GetQuatDef(),
		FNiagaraTypeDefinition::GetColorDef(),
		FNiagaraTypeDefinition::GetPositionDef(),
	};
}

void FNiagaraParameterComponentBinding::ExpandCandidate(const FNiagaraVariableBase& InAliasedParameter, TArray<FNiagaraVariableBase>& OutCandidates) const
{
	const TCHAR* ComponentNames = NiagaraParameterComponentBindingPrivate::GetComponentNames(InAliasedParameter.GetType());
	if (ComponentNames == nullptr || *ComponentNames == TEXT('\0'))
	{
		OutCandidates.Add(InAliasedParameter);
		return;
	}
	for (const TCHAR* ComponentName = ComponentNames; *ComponentName != TEXT('\0'); ++ComponentName)
	{
		OutCandidates.Emplace(InAliasedParameter.GetType(), NiagaraParameterComponentBindingPrivate::AppendComponent(InAliasedParameter.GetName(), *ComponentName));
	}
}

bool FNiagaraParameterComponentBinding::SetBoundParameter(const FNiagaraVariableBase& InAliasedParameter, const FNiagaraVariableBase& InResolvedParameter, const FNiagaraParameterBindingContext& Context)
{
	using namespace NiagaraParameterComponentBindingPrivate;

	const FNiagaraTypeDefinition& TypeDef = InAliasedParameter.GetType();
	const TCHAR* ComponentNames = GetComponentNames(TypeDef);
	FName AliasedName;
	FName ResolvedName;
	int32 AliasedComponent = INDEX_NONE;
	int32 ResolvedComponent = INDEX_NONE;
	if (ComponentNames == nullptr
		|| !SplitComponent(InAliasedParameter.GetName(), ComponentNames, AliasedName, AliasedComponent)
		|| !SplitComponent(InResolvedParameter.GetName(), ComponentNames, ResolvedName, ResolvedComponent)
		|| AliasedComponent != ResolvedComponent)
	{
		return false;
	}
	AliasedParameter = FNiagaraVariableBase(TypeDef, AliasedName);
	ResolvedParameter = FNiagaraVariableBase(TypeDef, ResolvedName);
	DisplayParameter = InAliasedParameter;
	Component = AliasedComponent;
	return true;
}

bool FNiagaraParameterComponentBinding::ClearBoundParameter(const FNiagaraParameterBindingContext& Context)
{
	AliasedParameter = FNiagaraVariableBase();
	ResolvedParameter = FNiagaraVariableBase();
	DisplayParameter = FNiagaraVariableBase();
	return true;
}

bool FNiagaraParameterComponentBinding::IsBindingAtDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) const
{
	const FNiagaraParameterComponentBinding DefaultBinding;
	return
		ResolvedParameter == DefaultBinding.ResolvedParameter &&
		AliasedParameter == DefaultBinding.AliasedParameter &&
		DisplayParameter == DefaultBinding.DisplayParameter &&
		DefaultValue == DefaultBinding.DefaultValue;
}

bool FNiagaraParameterComponentBinding::ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context)
{
	const FNiagaraParameterComponentBinding DefaultBinding;
	ResolvedParameter = DefaultBinding.ResolvedParameter;
	AliasedParameter = DefaultBinding.AliasedParameter;
	DisplayParameter = DefaultBinding.DisplayParameter;
	DefaultValue = DefaultBinding.DefaultValue;
	return true;
}

FConstStructView FNiagaraParameterComponentBinding::GetConstantValue() const
{
	const UScriptStruct* ScriptStruct = GetConstantTypeDef().GetScriptStruct();
	if (ScriptStruct == nullptr || ScriptStruct->GetStructureSize() != sizeof(DefaultValue))
	{
		return FConstStructView();
	}
	return FConstStructView(ScriptStruct, reinterpret_cast<const uint8*>(&DefaultValue));
}

bool FNiagaraParameterComponentBinding::SetConstantValue(FConstStructView Value)
{
	const UScriptStruct* ScriptStruct = GetConstantTypeDef().GetScriptStruct();
	if (ScriptStruct == nullptr || ScriptStruct->GetStructureSize() != sizeof(DefaultValue) || !Value.IsValid() || Value.GetMemory() == nullptr || Value.GetScriptStruct() != ScriptStruct)
	{
		return false;
	}
	FMemory::Memmove(&DefaultValue, Value.GetMemory(), sizeof(DefaultValue));
	return true;
}

void FNiagaraParameterComponentBinding::RenameEmitter(const FNiagaraParameterBindingContext& Context)
{
	if (Context.Emitter != nullptr && Context.Emitter->Emitter != nullptr)
	{
		OnRenameEmitter(Context.Emitter->Emitter->GetUniqueEmitterName());
	}
}

bool FNiagaraParameterComponentBinding::RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context)
{
	const FNiagaraVariableBase Previous = AliasedParameter;
	OnRenameVariable(OldParameter, NewParameter, NiagaraParameterComponentBindingPrivate::GetEmitterName(Context));
	return !(AliasedParameter == Previous);
}

bool FNiagaraParameterComponentBinding::RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context)
{
	const FNiagaraVariableBase Previous = AliasedParameter;
	OnRemoveVariable(Parameter, NiagaraParameterComponentBindingPrivate::GetEmitterName(Context));
	return !(AliasedParameter == Previous);
}

void FNiagaraParameterComponentBinding::OnRenameEmitter(FStringView EmitterName)
{
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString))
	{
		ResolvedParameter = AliasedParameter;
		ResolvedParameter.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, EmitterName);
	}
}

void FNiagaraParameterComponentBinding::OnRenameVariable(const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, FStringView EmitterName)
{
	if (AliasedParameter.GetName() == OldVariable.GetName() && AliasedParameter.GetType() == OldVariable.GetType())
	{
		if (!AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString) || ResolvedParameter.IsInNameSpace(EmitterName))
		{
			AliasedParameter = NewVariable;
			ResolvedParameter = AliasedParameter;
			ResolvedParameter.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, EmitterName);

			const TCHAR* ComponentNames = NiagaraParameterComponentBindingPrivate::GetComponentNames(AliasedParameter.GetType());
			FNameBuilder OldDisplayName(DisplayParameter.GetName());
			if (ComponentNames == nullptr || *ComponentNames == TEXT('\0'))
			{
				DisplayParameter.SetName(AliasedParameter.GetName());
			}
			else if (ensure(OldDisplayName.Len() > 0))
			{
				FNameBuilder NewDisplayName(AliasedParameter.GetName());
				NewDisplayName.AppendChar('.');
				NewDisplayName.AppendChar(OldDisplayName.LastChar());
				DisplayParameter.SetName(FName(NewDisplayName));
			}
		}
	}
}

void FNiagaraParameterComponentBinding::OnRemoveVariable(const FNiagaraVariableBase& OldVariable, FStringView EmitterName)
{
	if (AliasedParameter.GetName() == OldVariable.GetName() && AliasedParameter.GetType() == OldVariable.GetType())
	{
		if (!AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString) || ResolvedParameter.IsInNameSpace(EmitterName) )
		{
			AliasedParameter = FNiagaraVariableBase();
			ResolvedParameter = FNiagaraVariableBase();
			DisplayParameter = FNiagaraVariableBase();
		}
	}
}
#endif
