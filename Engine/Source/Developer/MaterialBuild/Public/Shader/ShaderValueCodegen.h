// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Shader/ShaderTypes.h"

#define UE_API MATERIALBUILD_API

namespace UE::Shader
{

struct FStructFieldInitializer
{
	FStructFieldInitializer() = default;
	FStructFieldInitializer(const FStringView& InName, const FType& InType) : Name(InName), Type(InType) {}

	FStringView Name;
	FType Type;
};

struct FStructTypeInitializer
{
	FStringView Name;
	TArrayView<const FStructFieldInitializer> Fields;
	bool bIsDerivativeType = false;
};

class FStructTypeRegistry
{
public:
	UE_API explicit FStructTypeRegistry(FMemStackBase& InAllocator);

	UE_API void EmitDeclarationsCode(FStringBuilderBase& OutCode) const;

	UE_API const FStructType* NewType(const FStructTypeInitializer& Initializer);

	/** An external struct type is opaque is far as the system is concerned, it's expected to be defined by the engine's HLSL code */
	UE_API const FStructType* NewExternalType(FStringView Name);

	UE_API const FStructType* FindType(uint64 Hash) const;

private:
	FMemStackBase* Allocator;
	TMap<uint64, const FStructType*> Types;
};

UE_API const TCHAR* ValueComponentToString(const FValueComponent& Component, EValueComponentType Type, FStringBuilderBase& OutString);
UE_API const TCHAR* ValueToString(const FValue& Value, EValueStringFormat Format, FStringBuilderBase& OutString);

} // namespace UE::Shader

#undef UE_API
