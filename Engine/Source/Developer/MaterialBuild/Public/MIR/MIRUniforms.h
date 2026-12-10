// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "MIR/MIRCommon.h"
#include "MIR/MIRTypes.h"

#if WITH_EDITOR

namespace MIR {

struct FValue;

// Index of a uniform table in its module.
struct FUniformTableId
{
	int32 Index = INDEX_NONE;

	bool IsValid() const { return Index != INDEX_NONE; }

	bool operator==(const FUniformTableId& Other) const = default;
};

// How the primitive buffer of a uniform table is laid out.
struct FUniformTableSettings
{
	// Whether primitive uniforms default to half precision unless overridden by explicit precision markup.
	bool bDefaultUniformsHalf = false;

	// Whether everything the vertex stage reads from the primitive buffer is laid out at its start.
	bool bVertexStageUniformsFirst = false;

	// Whether the primitive buffer can have half precision regions. Without it every value of the buffer is laid out at
	// full precision, explicit half precision markup included, and the buffer has no half precision head or tail.
	bool bAllowHalfUniforms = true;

	// Whether the primitive buffer is filled in allocation order with a float4 left empty after each allocation, instead
	// of packed.
	bool bPadUniforms = false;
};

// A primitive uniform: its uniform table and its index among the primitive uniforms of the table.
struct FPrimitiveUniformId
{
	FUniformTableId Table;
	int32 Index = INDEX_NONE;

	bool IsValid() const { return Index != INDEX_NONE; }
};

// A texture uniform: its uniform table and its index among the texture uniforms of the table.
struct FTextureUniformId
{
	FUniformTableId Table;
	int32 Index = INDEX_NONE;

	bool IsValid() const { return Index != INDEX_NONE; }
};

// What a module reads from the uniform buffer.
struct FUniform
{
	FType Type;

	// The value referring to the uniform, null when an extern declared it.
	const FValue* Ref = nullptr;

	// The stages reading the uniform.
	EStageMask Stages = EStageMask::None;
};

struct FPrimitiveUniform : FUniform
{
	// Offset of the first component in the primitive buffer, in words. In bits for a bool, which is bit packed.
	int32 Location = 0;

	// Number of components in the buffer, the leading ones of the type.
	int32 NumComponents = 0;
};

// A texture or a texture collection.
struct FTextureUniform : FUniform
{
	// Index among the texture uniforms of the same type.
	int32 Index = 0;
};

// Uniforms a module declares together: the live ones once the module is analyzed, and the layout of the buffer holding
// the primitive ones.
struct FUniformTable
{
	FUniformTableSettings Settings;

	// In the order analysis allocated them.
	TArray<FPrimitiveUniform> Primitives;
	TArray<FTextureUniform> Textures;

	// Size of the primitive buffer in float4s, and number of half precision float4s at its head and tail.
	int32 NumFloat4s = 0;
	int32 NumHalfHeadFloat4s = 0;
	int32 NumHalfTailFloat4s = 0;

	// Number of leading float4s holding everything the vertex stage reads. Zero unless those are laid out first.
	int32 NumVertexStageFloat4s = 0;
};

} // namespace MIR

#endif // WITH_EDITOR
