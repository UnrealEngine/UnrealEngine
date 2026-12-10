// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Shader/PreshaderEvaluate.h"
#include "Shader/PreshaderTypes.h"
#include "Materials/MaterialParameters.h"

namespace UE::Shader
{

inline void ReadPreshaderData(FPreshaderDataContext& RESTRICT Data, int32 Size, void* Result)
{
	FMemory::Memcpy(Result, Data.Ptr, Size);
	Data.Ptr += Size;
	checkSlow(Data.Ptr <= Data.EndPtr);
}

template<typename T>
inline T ReadPreshaderValue(FPreshaderDataContext& RESTRICT Data)
{
	T Result;
	ReadPreshaderData(Data, sizeof(T), &Result);
	return Result;
}

template<>
inline uint8 ReadPreshaderValue<uint8>(FPreshaderDataContext& RESTRICT Data)
{
	checkSlow(Data.Ptr < Data.EndPtr);
	return *Data.Ptr++;
}

template<>
inline FScriptName ReadPreshaderValue<FScriptName>(FPreshaderDataContext& RESTRICT Data)
{
	const int32 Index = ReadPreshaderValue<uint16>(Data);
	return Data.Names[Index];
}

template<>
inline FPreshaderType ReadPreshaderValue<FPreshaderType>(FPreshaderDataContext& RESTRICT Data)
{
	FPreshaderType Result;
	Result.ValueType = ReadPreshaderValue<EValueType>(Data);
	return Result;
}

template<>
FName ReadPreshaderValue<FName>(FPreshaderDataContext& RESTRICT Data) = delete;

template<>
inline FHashedMaterialParameterInfo ReadPreshaderValue<FHashedMaterialParameterInfo>(FPreshaderDataContext& RESTRICT Data)
{
	const FScriptName Name = ReadPreshaderValue<FScriptName>(Data);
	const int32 Index = ReadPreshaderValue<int32>(Data);
	const TEnumAsByte<EMaterialParameterAssociation> Association = ReadPreshaderValue<TEnumAsByte<EMaterialParameterAssociation>>(Data);
	return FHashedMaterialParameterInfo(Name, Association, Index);
}

inline void EvaluateConstantZero(FPreshaderStack& Stack, FPreshaderDataContext& RESTRICT Data)
{
	const FPreshaderType Type = ReadPreshaderValue<FPreshaderType>(Data);
	Stack.PushEmptyValue(Type); // Leave the empty value zero-initialized
}

inline void EvaluateConstant(FPreshaderStack& Stack, FPreshaderDataContext& RESTRICT Data)
{
	const FPreshaderType Type = ReadPreshaderValue<FPreshaderType>(Data);
	TArrayView<FValueComponent> Component = Stack.PushEmptyValue(Type);

	const FValueTypeDescription& TypeDesc = GetValueTypeDescription(Type.ValueType);
	const int32 ComponentSizeInBytes = TypeDesc.ComponentSizeInBytes;
	for (int32 Index = 0; Index < Component.Num(); ++Index)
	{
		ReadPreshaderData(Data, ComponentSizeInBytes, &Component[Index].Packed);
	}
}

} // namespace UE::Shader
