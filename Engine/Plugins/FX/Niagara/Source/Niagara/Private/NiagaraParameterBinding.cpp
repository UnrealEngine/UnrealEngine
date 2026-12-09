// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraParameterBinding.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEmitterBase.h"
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

	const UNiagaraEmitterBase* GetEmitter(const FNiagaraParameterBindingContext& Context)
	{
		return Context.Emitter != nullptr ? Context.Emitter->Emitter : nullptr;
	}
}

void FNiagaraParameterBinding::RenameEmitter(const FNiagaraParameterBindingContext& Context)
{
	if (const UNiagaraEmitterBase* Emitter = NiagaraParameterBindingPrivate::GetEmitter(Context))
	{
		OnRenameEmitter(Emitter->GetUniqueEmitterName());
	}
}

bool FNiagaraParameterBinding::RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context)
{
	const UNiagaraEmitterBase* Emitter = NiagaraParameterBindingPrivate::GetEmitter(Context);
	if (Emitter == nullptr)
	{
		return false;
	}
	const FNiagaraVariableBase Previous = AliasedParameter;
	OnRenameVariable(OldParameter, NewParameter, Emitter->GetUniqueEmitterName());
	return !(AliasedParameter == Previous);
}

bool FNiagaraParameterBinding::RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context)
{
	const UNiagaraEmitterBase* Emitter = NiagaraParameterBindingPrivate::GetEmitter(Context);
	if (Emitter == nullptr)
	{
		return false;
	}
	const FNiagaraVariableBase Previous = AliasedParameter;
	OnRemoveVariable(Parameter, Emitter->GetUniqueEmitterName());
	return !(AliasedParameter == Previous);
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

void FNiagaraParameterBinding::GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const
{
	OutConstraints.Usage = BindingUsage;
	OutConstraints.AllowedTypeDefinitions = AllowedTypeDefinitions;
	OutConstraints.AllowedDataInterfaces.Reset(AllowedDataInterfaces.Num());
	for (const TObjectPtr<UClass>& Class : AllowedDataInterfaces)
	{
		OutConstraints.AllowedDataInterfaces.Add(Class);
	}
	OutConstraints.AllowedObjects.Reset(AllowedObjects.Num());
	for (const TObjectPtr<UClass>& Class : AllowedObjects)
	{
		OutConstraints.AllowedObjects.Add(Class);
	}
	OutConstraints.AllowedInterfaces.Reset(AllowedInterfaces.Num());
	for (const TObjectPtr<UClass>& Class : AllowedInterfaces)
	{
		OutConstraints.AllowedInterfaces.Add(Class);
	}
}

bool FNiagaraParameterBinding::ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context)
{
	SetToDefault();
	return true;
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

FConstStructView FNiagaraParameterBindingWithValue::GetConstantValue() const
{
	const UScriptStruct* ScriptStruct = DefaultResolvedParameter.GetType().GetScriptStruct();
	// A view of an undersized value would let a typed reader run past the array.
	if (ScriptStruct == nullptr || DefaultValue.Num() != ScriptStruct->GetStructureSize())
	{
		return FConstStructView();
	}
	return FConstStructView(ScriptStruct, DefaultValue.GetData());
}

bool FNiagaraParameterBindingWithValue::SetConstantValue(FConstStructView Value)
{
	// A view can name a struct with no memory, which the copy below would read through.
	const UScriptStruct* ScriptStruct = DefaultResolvedParameter.GetType().GetScriptStruct();
	if (ScriptStruct == nullptr || !Value.IsValid() || Value.GetMemory() == nullptr || Value.GetScriptStruct() != ScriptStruct)
	{
		return false;
	}
	if (DefaultValue.Num() != ScriptStruct->GetStructureSize())
	{
		return false;
	}
	// Our own view would make the copy below overlap itself.
	if (Value.GetMemory() == DefaultValue.GetData())
	{
		return true;
	}
	SetDefaultValueEditorOnly(Value.GetMemory());
	return true;
}

bool FNiagaraParameterBindingWithInlineValue::HasDefaultValueEditorOnly() const
{
	return true;
}

TConstArrayView<uint8> FNiagaraParameterBindingWithInlineValue::GetDefaultValueEditorOnly() const
{
	const FNiagaraTypeDefinition& ValueType = GetValueType();
	const int32 ValueSize = ValueType.IsUObject() ? 0 : FMath::Min<int32>(ValueType.GetSize(), sizeof(InlineValue));
	return MakeArrayView(reinterpret_cast<const uint8*>(&InlineValue), ValueSize);
}

void FNiagaraParameterBindingWithInlineValue::SetDefaultValueEditorOnly(TConstArrayView<uint8> Memory)
{
	check(Memory.Num() <= sizeof(InlineValue));
	FVector4f NewValue = FVector4f::Zero();
	FMemory::Memcpy(&NewValue, Memory.GetData(), Memory.Num());
	InlineValue = NewValue;
}

void FNiagaraParameterBindingWithInlineValue::SetDefaultValueEditorOnly(const uint8* Memory)
{
	SetDefaultValueEditorOnly(MakeArrayView(Memory, GetDefaultValueEditorOnly().Num()));
}
#endif
