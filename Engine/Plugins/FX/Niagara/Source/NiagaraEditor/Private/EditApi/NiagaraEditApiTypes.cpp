// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiTypes.h"

#include "NiagaraTypeRegistry.h"
#include "NiagaraTypes.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiTypes)

FNiagaraApiTypeDescriptor FNiagaraApiTypeDescriptor::FromTypeDefinition(const FNiagaraTypeDefinition& TypeDefinition)
{
	FNiagaraApiTypeDescriptor Descriptor;
	if (!TypeDefinition.IsValid())
	{
		return Descriptor;
	}

	if (UEnum* Enum = TypeDefinition.GetEnum())
	{
		Descriptor.ClassStructOrEnum = Enum;
	}
	else if (UClass* Class = TypeDefinition.GetClass())
	{
		Descriptor.ClassStructOrEnum = Class;
	}
	else
	{
		Descriptor.ClassStructOrEnum = TypeDefinition.GetScriptStruct();
	}
	Descriptor.bIsStatic = TypeDefinition.IsStatic();
	return Descriptor;
}

bool FNiagaraApiTypeDescriptor::ToTypeDefinition(FNiagaraTypeDefinition& OutTypeDefinition, FString& OutError) const
{
	FNiagaraTypeDefinition Base;
	if (UEnum* Enum = Cast<UEnum>(ClassStructOrEnum))
	{
		Base = FNiagaraTypeDefinition(Enum);
	}
	else if (UClass* Class = Cast<UClass>(ClassStructOrEnum))
	{
		Base = FNiagaraTypeDefinition(Class);
	}
	else if (UScriptStruct* Struct = Cast<UScriptStruct>(ClassStructOrEnum))
	{
		if (!FNiagaraTypeHelper::IsNiagaraFriendlyTopLevelStruct(Struct, ENiagaraStructConversion::UserFacing))
		{
			OutError = FString::Printf(TEXT("'%s' is not a Niagara type."), *Struct->GetName());
			return false;
		}
		Base = FNiagaraTypeDefinition(Struct, FNiagaraTypeDefinition::EAllowUnfriendlyStruct::Deny);
		if (!FNiagaraTypeRegistry::GetRegisteredTypes().Contains(Base))
		{
			OutError = FString::Printf(TEXT("'%s' is not a registered Niagara type."), *Struct->GetName());
			return false;
		}
	}
	else
	{
		OutError = ClassStructOrEnum != nullptr
			? FString::Printf(TEXT("'%s' is not a struct, enum or class, so it is not a Niagara type."), *ClassStructOrEnum->GetName())
			: FString(TEXT("The type descriptor is empty."));
		return false;
	}

	OutTypeDefinition = bIsStatic ? Base.ToStaticDef() : Base;
	return true;
}

FString FNiagaraApiTypeDescriptor::ToDisplayString() const
{
	const FString TypeName = ClassStructOrEnum != nullptr ? ClassStructOrEnum->GetName() : FString(TEXT("None"));
	return bIsStatic ? FString::Printf(TEXT("static %s"), *TypeName) : TypeName;
}

FNiagaraApiVariableDescriptor FNiagaraApiVariableDescriptor::FromVariable(const FNiagaraVariableBase& Variable)
{
	FNiagaraApiVariableDescriptor Descriptor;
	Descriptor.Name = Variable.GetName();
	Descriptor.Type = FNiagaraApiTypeDescriptor::FromTypeDefinition(Variable.GetType());
	return Descriptor;
}

bool FNiagaraApiVariableDescriptor::ToVariable(FNiagaraVariableBase& OutVariable, FString& OutError) const
{
	FNiagaraTypeDefinition TypeDefinition;
	if (!Type.ToTypeDefinition(TypeDefinition, OutError))
	{
		return false;
	}
	OutVariable = FNiagaraVariableBase(TypeDefinition, Name);
	return true;
}

FString FNiagaraApiVariableDescriptor::ToDisplayString() const
{
	return FString::Printf(TEXT("%s (%s)"), *Name.ToString(), *Type.ToDisplayString());
}
