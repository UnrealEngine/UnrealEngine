// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraParameterBinding.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraParameterReferences.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraParameterBinding)

#if WITH_EDITORONLY_DATA
namespace NiagaraParameterBindingPrivate
{
	void ForEachBinding(UObject* InObject, TFunctionRef<void(FNiagaraParameterBinding&)> Operation)
	{
		FNiagaraParameterReferenceWalk::ForEachReference(
			InObject,
			[&Operation](const FNiagaraParameterReference& Reference)
			{
				if (Reference.Kind == ENiagaraParameterBindingKind::ParameterBinding)
				{
					Operation(*static_cast<FNiagaraParameterBinding*>(Reference.Binding));
				}
			}
		);
	}
}

void FNiagaraParameterBinding::OnRenameEmitter(FStringView EmitterName)
{
	if (AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString))
	{
		ResolvedParameter = AliasedParameter;
		ResolvedParameter.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, EmitterName);
	}
	if (DefaultAliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString))
	{
		DefaultResolvedParameter = DefaultAliasedParameter;
		DefaultResolvedParameter.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, EmitterName);
	}
}

void FNiagaraParameterBinding::OnRenameVariable(const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, FStringView EmitterName)
{
	if (AliasedParameter.GetName() == OldVariable.GetName() && AliasedParameter.GetType() == OldVariable.GetType())
	{
		if (!AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString) || ResolvedParameter.IsInNameSpace(EmitterName))
		{
			AliasedParameter = NewVariable;
			ResolvedParameter = AliasedParameter;
			ResolvedParameter.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, EmitterName);
		}
	}
}

void FNiagaraParameterBinding::OnRemoveVariable(const FNiagaraVariableBase& OldVariable, FStringView EmitterName)
{
	if (AliasedParameter.GetName() == OldVariable.GetName() && AliasedParameter.GetType() == OldVariable.GetType())
	{
		if (!AliasedParameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString) || ResolvedParameter.IsInNameSpace(EmitterName))
		{
			AliasedParameter = DefaultAliasedParameter;
			ResolvedParameter = DefaultResolvedParameter;
		}
	}
}

void FNiagaraParameterBinding::SetDefaultParameter(const FNiagaraVariable& Variable)
{
	DefaultResolvedParameter = Variable;
	DefaultAliasedParameter = Variable;

	SetToDefault();
}

void FNiagaraParameterBinding::SetToDefault()
{
	AliasedParameter = DefaultAliasedParameter;
	ResolvedParameter = DefaultResolvedParameter;

	if (HasDefaultValueEditorOnly() && DefaultAliasedParameter.IsDataAllocated())
	{
		SetDefaultValueEditorOnly(MakeArrayView(DefaultAliasedParameter.GetData(), DefaultAliasedParameter.GetAllocatedSizeInBytes()));
	}
}

bool FNiagaraParameterBinding::IsSetToDefault() const
{
	if (HasDefaultValueEditorOnly() && DefaultAliasedParameter.IsDataAllocated())
	{
		TConstArrayView<uint8> DefaultValue = GetDefaultValueEditorOnly();
		check(DefaultValue.Num() == DefaultAliasedParameter.GetAllocatedSizeInBytes());
		if ( FMemory::Memcmp(DefaultValue.GetData(), DefaultAliasedParameter.GetData(), DefaultAliasedParameter.GetAllocatedSizeInBytes()) != 0 )
		{
			return false;
		}
	}
	return AliasedParameter == DefaultAliasedParameter;
}

FString FNiagaraParameterBinding::ToString() const
{
	TStringBuilder<128> Builder;
	Builder.Append(TEXT("Type("));
	Builder.Append(ResolvedParameter.GetType().GetName());
	Builder.Append(TEXT(") Name("));
	ResolvedParameter.GetName().ToString(Builder);
	if (HasDefaultValueEditorOnly())
	{
		TConstArrayView<uint8> DefaultValue = GetDefaultValueEditorOnly();
		Builder.Append(TEXT(") Value("));
		Builder.Append(BytesToHex(DefaultValue.GetData(), DefaultValue.Num()));
	}
	Builder.Append(TEXT(")"));
	return Builder.ToString();
}

void FNiagaraParameterBinding::ForEachRenameEmitter(UObject* InObject, FStringView EmitterName)
{
	using namespace NiagaraParameterBindingPrivate;

	ForEachBinding(InObject, [EmitterName](FNiagaraParameterBinding& Binding) { Binding.OnRenameEmitter(EmitterName); });
}

void FNiagaraParameterBinding::ForEachRenameVariable(UObject* InObject, const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, FStringView EmitterName)
{
	using namespace NiagaraParameterBindingPrivate;

	ForEachBinding(InObject, [&OldVariable, &NewVariable, EmitterName](FNiagaraParameterBinding& Binding) { Binding.OnRenameVariable(OldVariable, NewVariable, EmitterName); });
}

void FNiagaraParameterBinding::ForEachRemoveVariable(UObject* InObject, const FNiagaraVariableBase& OldVariable, FStringView EmitterName)
{
	using namespace NiagaraParameterBindingPrivate;

	ForEachBinding(InObject, [&OldVariable, EmitterName](FNiagaraParameterBinding& Binding) { Binding.OnRemoveVariable(OldVariable, EmitterName); });
}

bool FNiagaraParameterBindingWithValue::HasDefaultValueEditorOnly() const
{
	return true;
}

TConstArrayView<uint8> FNiagaraParameterBindingWithValue::GetDefaultValueEditorOnly() const
{
	check(DefaultValue.Num() > 0);
	return DefaultValue;
}

void FNiagaraParameterBindingWithValue::SetDefaultValueEditorOnly(TConstArrayView<uint8> Memory)
{
	DefaultValue = Memory;
}

void FNiagaraParameterBindingWithValue::SetDefaultValueEditorOnly(const uint8* Memory)
{
	check(DefaultValue.Num() > 0);
	FMemory::Memcpy(DefaultValue.GetData(), Memory, DefaultValue.Num());
}
#endif
