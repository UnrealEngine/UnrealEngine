// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Misc/EnumClassFlags.h"

// What the builtins UMSL code names read, which a material must know before the code is translated, like it knows it of
// the expressions of a graph (see FMaterialCachedExpressionData). The builtins declare it where the compiler registers
// them (see UMSLCompiler.cpp).
enum class EUMSLBuiltinUsage : uint8
{
	None = 0,

	// A value interpolated from the vertex stage, like a Vertex Interpolator expression.
	VertexInterpolator = 1 << 0,

	// The random value of the instance, like a Per Instance Random expression.
	PerInstanceRandom = 1 << 1,

	// The custom data of the instance, like a Per Instance Custom Data expression.
	PerInstanceCustomData = 1 << 2,

	// The color of the scene, like a Scene Color expression.
	SceneColor = 1 << 3,

	// A world position, like a World Position or an Actor Position expression.
	WorldPosition = 1 << 4,

	// A sample of a material cache at a world position through the field the shaded primitive binds automatically, like a
	// Material Cache expression sampling a field in the Auto bind mode.
	MaterialCacheAutoField = 1 << 5,
};

ENUM_CLASS_FLAGS(EUMSLBuiltinUsage);

// What UMSL code uses, as far as its tokens tell (see GetUMSLCodeUsage).
struct FUMSLCodeUsage
{
	// What the builtins the code names read.
	EUMSLBuiltinUsage Builtins = EUMSLBuiltinUsage::None;

	// The material attributes the code may set, by index in the material attributes aggregate (see
	// MaterialAttributesAggregate::Get).
	TArray<int32, TInlineAllocator<16>> AssignedMaterialAttributes;
};

// Returns what Code uses, from its tokens alone, without translating it nor resolving what its values are:
//  - the builtins it names, resolved through the symbols of the language, e.g. UE::SceneColor, and the ones their optional
//    arguments default to; a method is counted by its name, whatever the type of its object;
//  - the material attributes it may set: code sets an attribute only by naming it as the member it assigns, e.g.
//    M.BaseColor = ... or { .BaseColor = ... }. A member of the same name of another struct counts too.
// Names are matched exactly, like the compiler does. Code with a lexical error is only read up to it: it doesn't translate.
FUMSLCodeUsage GetUMSLCodeUsage(FStringView Code);

#endif // WITH_EDITOR
