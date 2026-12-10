// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "CoreTypes.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRUniforms.h"

#if WITH_EDITOR

namespace MIR {

// Fills a uniform table of a module with its live uniforms.
struct FUniformAllocator
{
	// Adds a primitive uniform to the table. Ref is the value referring to it, null for a uniform an extern declares.
	FPrimitiveUniformId AddPrimitiveUniform(FType Type, const FValue* Ref = nullptr);

	// Adds a texture or texture collection uniform to the table and gives it its index among the ones of its type.
	FTextureUniformId AddTextureUniform(FType Type, const FValue* Ref = nullptr);

	// The table being filled and its id in the module.
	FUniformTableId TableId;
	FUniformTable Table;

	TMap<FType, int32> NumTexturesByType;
};

} // namespace MIR

#endif // WITH_EDITOR
