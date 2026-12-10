// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiLiterals.h"

#include "EditApi/NiagaraEditApiUtilities.h"
#include "HAL/UnrealMemory.h"
#include "NiagaraDataInterface.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiLiterals)

namespace NiagaraEditApiLiteralsPrivate
{
	using UE::Niagara::EditApi::RaiseError;

	template<typename TValue>
	FNiagaraApiLiteral MakeValue(const FNiagaraTypeDefinition& Type, const TValue& Value)
	{
		return FNiagaraApiLiteral(Type, FNiagaraVariant(&Value, sizeof(Value)));
	}

	template<typename TValue>
	bool ReadValue(const FNiagaraApiLiteral& Literal, const FNiagaraTypeDefinition& ExpectedType, TValue& OutValue)
	{
		FNiagaraTypeDefinition Type;
		FNiagaraVariant Value;
		FString Error;
		if (!Literal.ToNative(Type, Value, Error))
		{
			RaiseError<void>(Error);
			return false;
		}
		if (Type != ExpectedType || Value.GetMode() != ENiagaraVariantMode::Bytes || Value.GetNumBytes() != sizeof(TValue))
		{
			RaiseError<void>(TEXT("The literal does not have the requested Niagara type."));
			return false;
		}
		FMemory::Memcpy(&OutValue, Value.GetBytes(), sizeof(TValue));
		return true;
	}
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeInt(int32 Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetIntDef(), Value);
}

int32 UNiagaraEditApiLiterals::GetInt(const FNiagaraApiLiteral& Literal) const
{
	int32 Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetIntDef(), Stored) ? Stored : 0;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeFloat(float Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetFloatDef(), Value);
}

float UNiagaraEditApiLiterals::GetFloat(const FNiagaraApiLiteral& Literal) const
{
	float Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetFloatDef(), Stored) ? Stored : 0.0f;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeVector2(FVector2D Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetVec2Def(), FVector2f(Value));
}

FVector2D UNiagaraEditApiLiterals::GetVector2(const FNiagaraApiLiteral& Literal) const
{
	FVector2f Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetVec2Def(), Stored) ? FVector2D(Stored) : FVector2D::ZeroVector;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeVector(FVector Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetVec3Def(), FVector3f(Value));
}

FVector UNiagaraEditApiLiterals::GetVector(const FNiagaraApiLiteral& Literal) const
{
	FVector3f Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetVec3Def(), Stored) ? FVector(Stored) : FVector::ZeroVector;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeVector4(FVector4 Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetVec4Def(), FVector4f(Value));
}

FVector4 UNiagaraEditApiLiterals::GetVector4(const FNiagaraApiLiteral& Literal) const
{
	FVector4f Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetVec4Def(), Stored) ? FVector4(Stored) : FVector4(0.0);
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakePosition(FVector Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetPositionDef(), Value);
}

FVector UNiagaraEditApiLiterals::GetPosition(const FNiagaraApiLiteral& Literal) const
{
	FVector Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetPositionDef(), Stored) ? Stored : FVector::ZeroVector;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeColor(FLinearColor Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetColorDef(), Value);
}

FLinearColor UNiagaraEditApiLiterals::GetColor(const FNiagaraApiLiteral& Literal) const
{
	FLinearColor Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetColorDef(), Stored) ? Stored : FLinearColor::Black;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeQuat(FQuat Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetQuatDef(), FQuat4f(Value));
}

FQuat UNiagaraEditApiLiterals::GetQuat(const FNiagaraApiLiteral& Literal) const
{
	FQuat4f Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetQuatDef(), Stored) ? FQuat(Stored) : FQuat::Identity;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeMatrix(FMatrix Value) const
{
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetMatrix4Def(), FMatrix44f(Value));
}

FMatrix UNiagaraEditApiLiterals::GetMatrix(const FNiagaraApiLiteral& Literal) const
{
	FMatrix44f Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetMatrix4Def(), Stored) ? FMatrix(Stored) : FMatrix::Identity;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeBool(bool Value) const
{
	FNiagaraBool Stored;
	Stored.SetValue(Value);
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetBoolDef(), Stored);
}

bool UNiagaraEditApiLiterals::GetBool(const FNiagaraApiLiteral& Literal) const
{
	FNiagaraBool Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetBoolDef(), Stored) && Stored.GetValue();
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeID(int32 Index, int32 AcquireTag) const
{
	FNiagaraID Stored;
	Stored.Index = Index;
	Stored.AcquireTag = AcquireTag;
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition::GetIDDef(), Stored);
}

FNiagaraID UNiagaraEditApiLiterals::GetID(const FNiagaraApiLiteral& Literal) const
{
	FNiagaraID Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, FNiagaraTypeDefinition::GetIDDef(), Stored) ? Stored : FNiagaraID();
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeEnum(UEnum* Enum, int32 Value) const
{
	if (Enum == nullptr || Enum->GetIndexByValue(Value) == INDEX_NONE)
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraApiLiteral>(TEXT("The value must be declared by a non-null enum."));
	}
	return NiagaraEditApiLiteralsPrivate::MakeValue(FNiagaraTypeDefinition(Enum), Value);
}

int32 UNiagaraEditApiLiterals::GetEnum(const FNiagaraApiLiteral& Literal) const
{
	FNiagaraTypeDefinition Type;
	FNiagaraVariant Value;
	FString Error;
	if (!Literal.ToNative(Type, Value, Error))
	{
		return UE::Niagara::EditApi::RaiseError<int32>(Error);
	}
	if (Type.GetEnum() == nullptr || Type.IsStatic())
	{
		return UE::Niagara::EditApi::RaiseError<int32>(TEXT("The literal is not an enum value."));
	}
	int32 Stored;
	return NiagaraEditApiLiteralsPrivate::ReadValue(Literal, Type, Stored) ? Stored : 0;
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeObject(const FNiagaraApiTypeDescriptor& Type, UObject* Object) const
{
	FNiagaraTypeDefinition NativeType;
	FString Error;
	if (!Type.ToTypeDefinition(NativeType, Error))
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraApiLiteral>(Error);
	}
	if (!NativeType.IsUObject() || NativeType.IsDataInterface() || NativeType.IsStatic() || (Object != nullptr && !Object->IsA(NativeType.GetClass())))
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraApiLiteral>(TEXT("The object must be compatible with the declared Niagara object type."));
	}
	return FNiagaraApiLiteral(NativeType, FNiagaraVariant(TObjectPtr<UObject>(Object)));
}

UObject* UNiagaraEditApiLiterals::GetObject(const FNiagaraApiLiteral& Literal) const
{
	FNiagaraTypeDefinition Type;
	FNiagaraVariant Value;
	FString Error;
	if (!Literal.ToNative(Type, Value, Error))
	{
		return UE::Niagara::EditApi::RaiseError<UObject*>(Error);
	}
	if (!Type.IsUObject() || Type.IsDataInterface())
	{
		return UE::Niagara::EditApi::RaiseError<UObject*>(TEXT("The literal is not an object reference."));
	}
	return Value.GetUObject();
}

FNiagaraApiLiteral UNiagaraEditApiLiterals::MakeDataInterface(UNiagaraDataInterface* DataInterface) const
{
	if (DataInterface == nullptr)
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraApiLiteral>(TEXT("A data-interface literal requires a non-null instance."));
	}
	return FNiagaraApiLiteral(FNiagaraTypeDefinition(DataInterface->GetClass()), FNiagaraVariant(DataInterface));
}

UNiagaraDataInterface* UNiagaraEditApiLiterals::GetDataInterface(const FNiagaraApiLiteral& Literal) const
{
	FNiagaraTypeDefinition Type;
	FNiagaraVariant Value;
	FString Error;
	if (!Literal.ToNative(Type, Value, Error))
	{
		return UE::Niagara::EditApi::RaiseError<UNiagaraDataInterface*>(Error);
	}
	if (!Type.IsDataInterface())
	{
		return UE::Niagara::EditApi::RaiseError<UNiagaraDataInterface*>(TEXT("The literal is not a data interface."));
	}
	return Value.GetDataInterface();
}

FString UNiagaraEditApiLiterals::DescribeType(const FNiagaraTypeDefinition& Type)
{
	const FString TypeName = FNiagaraApiTypeDescriptor::FromTypeDefinition(Type).ToDisplayString();
	const TPair<const FNiagaraTypeDefinition&, const TCHAR*> Makers[] =
	{
		{ FNiagaraTypeDefinition::GetIntDef(), TEXT("make_int") },
		{ FNiagaraTypeDefinition::GetFloatDef(), TEXT("make_float") },
		{ FNiagaraTypeDefinition::GetVec2Def(), TEXT("make_vector2") },
		{ FNiagaraTypeDefinition::GetVec3Def(), TEXT("make_vector") },
		{ FNiagaraTypeDefinition::GetVec4Def(), TEXT("make_vector4") },
		{ FNiagaraTypeDefinition::GetPositionDef(), TEXT("make_position") },
		{ FNiagaraTypeDefinition::GetColorDef(), TEXT("make_color") },
		{ FNiagaraTypeDefinition::GetQuatDef(), TEXT("make_quat") },
		{ FNiagaraTypeDefinition::GetMatrix4Def(), TEXT("make_matrix") },
		{ FNiagaraTypeDefinition::GetBoolDef(), TEXT("make_bool") },
		{ FNiagaraTypeDefinition::GetIDDef(), TEXT("make_id") },
	};
	for (const TPair<const FNiagaraTypeDefinition&, const TCHAR*>& Maker : Makers)
	{
		if (Type == Maker.Key)
		{
			return FString::Printf(TEXT("%s (literals.%s)"), *TypeName, Maker.Value);
		}
	}

	const TCHAR* Maker = Type.IsEnum() ? TEXT("make_enum") : Type.IsDataInterface() ? TEXT("make_data_interface") : Type.IsUObject() ? TEXT("make_object") : nullptr;
	return Maker != nullptr ? FString::Printf(TEXT("%s (literals.%s)"), *TypeName, Maker) : TypeName;
}
