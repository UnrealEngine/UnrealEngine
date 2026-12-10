// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiLiteral.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiLiteral)

FNiagaraApiLiteral::FNiagaraApiLiteral(const FNiagaraTypeDefinition& InType, const FNiagaraVariant& InValue)
	: Type(FNiagaraApiTypeDescriptor::FromTypeDefinition(InType)), Value(FNiagaraVariant::CopyForAuthoredParameter(InType, InValue))
{
}

bool FNiagaraApiLiteral::ToNative(FNiagaraTypeDefinition& OutType, FNiagaraVariant& OutValue, FString& OutError) const
{
	if (!Type.ToTypeDefinition(OutType, OutError))
	{
		return false;
	}
	const FNiagaraTypeDefinition& StorageType = OutType == FNiagaraTypeDefinition::GetPositionDef() ? FNiagaraTypeHelper::GetVectorDef() : OutType;
	if (!Value.IsValidLiteral(StorageType))
	{
		OutError = FString::Printf(TEXT("The literal has no supported value for '%s'."), *Type.ToDisplayString());
		return false;
	}
	OutValue = Value;
	return true;
}

bool FNiagaraApiLiteral::ToStorage(FNiagaraTypeDefinition& OutType, FNiagaraVariant& OutValue, FString& OutError) const
{
	if (!ToNative(OutType, OutValue, OutError))
	{
		return false;
	}
	if (OutType == FNiagaraTypeDefinition::GetPositionDef())
	{
		FVector Position;
		FMemory::Memcpy(&Position, OutValue.GetBytes(), sizeof(Position));
		const FNiagaraPosition StoredPosition{ FVector3f(Position) };
		OutValue = FNiagaraVariant(&StoredPosition, sizeof(StoredPosition));
	}
	return true;
}

FNiagaraApiLiteral UE::Niagara::EditApi::MakeLiteral(const FNiagaraTypeDefinition& Type, FConstStructView Value)
{
	const bool bIsOfType = Value.IsValid() && Value.GetMemory() != nullptr && Value.GetScriptStruct() == Type.GetScriptStruct();
	return bIsOfType ? FNiagaraApiLiteral(Type, FNiagaraVariant(Value.GetMemory(), Value.GetScriptStruct()->GetStructureSize())) : FNiagaraApiLiteral();
}

FConstStructView UE::Niagara::EditApi::MakeStructView(const FNiagaraTypeDefinition& Type, const FNiagaraVariant& Value)
{
	const UScriptStruct* Struct = Type.GetScriptStruct();
	return Struct != nullptr && Value.GetNumBytes() == Struct->GetStructureSize() ? FConstStructView(Struct, Value.GetBytes()) : FConstStructView();
}
