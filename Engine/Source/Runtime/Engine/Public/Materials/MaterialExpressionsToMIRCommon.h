// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Materials/MIR/MIREmitter.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionWorldPosition.h"

#define UE_API ENGINE_API

namespace MaterialToMIR
{

// Emits and returns the Texture Coordinates value with given index (i.e. TexCoord0, TexCoord1, etc).
// Note: returned type is a float2
UE_API MIR::FValueRef EmitTexCoord(MIR::FEmitter& Em, int32 Index);

// Emits and returns the local space position (float3) for the requested origin and offset mode.
UE_API MIR::FValueRef EmitLocalPosition(MIR::FEmitter& Em, ELocalPositionOrigin LocalOrigin, EPositionIncludedOffsets IncludedOffsets);

// Emits and returns the world space position for the requested offset mode. 
// Returned type is a float3 (camera-relative variants) or double3 (absolute variants).
UE_API MIR::FValueRef EmitWorldPosition(MIR::FEmitter& Em, EWorldPositionIncludedOffsets WorldPositionShaderOffset);

// Sanitizes to correct float/double type and returns InWorldPosition if it is valid.
// Otherwise emits and returns the world position with appropriate camera relative or absolute origin.
UE_API MIR::FValueRef EmitWorldPositionOrDefault(MIR::FEmitter& Em, MIR::FValueRef InWorldPosition, EPositionOrigin PositionOrigin);

// Emits and returns the world space pixel normal value (float3).
UE_API MIR::FValueRef EmitPixelNormalWS(MIR::FEmitter& Em);

// Emits and returns the vertex normal value (float3).
UE_API MIR::FValueRef EmitVertexNormal(MIR::FEmitter& Em);

// Emits and returns the vertex tangent value (float3).
UE_API MIR::FValueRef EmitVertexTangent(MIR::FEmitter& Em);

// Emits and returns the custom primitive data value with given index (float).
UE_API MIR::FValueRef EmitCustomPrimitiveDataFloat1(MIR::FEmitter& Em, int32 Index);

// Emits and returns the custom primitive data value starting from given index (float4).
// This is equivalent to `Em.Vector(EmitCustomPrimitiveDataFloat1(Em, 10), ..., EmitCustomPrimitiveDataFloat1(Em, 13))`.
UE_API MIR::FValueRef EmitCustomPrimitiveDataFloat4(MIR::FEmitter& Em, int32 Index);

// Verifies that Input is connected to a real expression, tracing through any reroute nodes iteratively.
// Emits a compile error via Em.Errorf if the input is unconnected (or only connected through a dangling reroute chain).
void CheckInputIsConnected(MIR::FEmitter& Em, FExpressionInput& Input, const TCHAR* InputName);

} // MaterialToMIR

#undef UE_API

#endif // WITH_EDITOR
