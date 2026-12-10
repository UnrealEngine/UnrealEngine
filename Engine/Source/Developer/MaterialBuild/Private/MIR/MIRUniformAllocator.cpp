// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MIR/MIRUniformAllocator.h"

#if WITH_EDITOR

namespace MIR {

FPrimitiveUniformId FUniformAllocator::AddPrimitiveUniform(FType Type, const FValue* Ref)
{
	FPrimitiveUniform& Uniform = Table.Primitives.AddDefaulted_GetRef();
	Uniform.Type = Type;
	Uniform.Ref = Ref;
	return { TableId, Table.Primitives.Num() - 1 };
}

FTextureUniformId FUniformAllocator::AddTextureUniform(FType Type, const FValue* Ref)
{
	FTextureUniform& Uniform = Table.Textures.AddDefaulted_GetRef();
	Uniform.Type = Type;
	Uniform.Ref = Ref;
	Uniform.Index = NumTexturesByType.FindOrAdd(Type)++;
	return { TableId, Table.Textures.Num() - 1 };
}

} // namespace MIR

#endif // WITH_EDITOR
