// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Materials/MIR/MIREmitter.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionTextureObjectFromCollection.h"
#include "Materials/MaterialExpressionWorldPosition.h"

class UTextureCollection;

#define UE_API ENGINE_API

namespace MaterialToMIR
{

// Inverse of MIR::FType::FromMaterialValueType. Returns the EMaterialValueType that best matches the given MIR type,
// or MCT_Unknown when no exact mapping exists. Useful when an MIR value has no backing UObject (e.g. textures produced
// by an FExtern) and the legacy material API still needs an EMaterialValueType.
UE_API EMaterialValueType MaterialValueTypeFromMIRType(MIR::FType Type);

// Maps a MIR analysis stage to its EShaderFrequency mask bit, for recording which shader stages reference a uniform.
UE_API EShaderFrequencyMask StageToShaderFrequencyMask(MIR::EStage Stage);

// Verifies that Input is connected to a real expression, tracing through any reroute nodes iteratively.
// Emits a compile error via Em.Errorf if the input is unconnected (or only connected through a dangling reroute chain).
void CheckInputIsConnected(MIR::FEmitter& Em, FExpressionInput& Input, const TCHAR* InputName);

// --- Named emitters wrapping individual extern declarations from BaseMaterialExpressions.ini. ---

UE_API MIR::FValueRef EmitViewportUV(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitCameraVector(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitReflectionVector(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitPixelDepth(MIR::FEmitter& Em);

UE_API MIR::FValueRef EmitObjectLocalBoundsMin(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitObjectLocalBoundsMax(MIR::FEmitter& Em);

UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsHalf(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsFull(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsMin(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsMax(MIR::FEmitter& Em);

// ParticleSubUVCoords0 supports an optional dependency operand to sequence it after another value.
UE_API MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em, MIR::FValueRef Dependency);
UE_API MIR::FValueRef EmitParticleSubUVCoords1(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitParticleSubUVLerp(MIR::FEmitter& Em);

UE_API MIR::FValueRef EmitTangentToWorld(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetPreViewTranslation(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetLocalToWorldDF(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetWorldToLocalDF(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetWorldToLocal(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitTranslatedWorldToCameraView(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitTranslatedWorldToView(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitCameraViewToTranslatedWorld(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitViewToTranslatedWorld(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitWorldToParticle(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetWorldToParticle(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitParticleToWorld(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetParticleToWorld(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetWorldToInstance(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetWorldToInstanceDF(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetInstanceToWorldDF(MIR::FEmitter& Em);
UE_API MIR::FValueRef EmitGetInstanceToWorld(MIR::FEmitter& Em);

// Emits and returns the Texture Coordinates value with given index (i.e. TexCoord0, TexCoord1, etc).
// Note: returned type is a float2
UE_API MIR::FValueRef EmitTexCoord(MIR::FEmitter& Em, int32 Index);

// Wraps a UV value with a pass-through marker extern whose Analyze callback sets the PotentiallyManipulateTexCoords flag.
UE_API MIR::FValueRef EmitPotentiallyManipulatedTexCoord(MIR::FEmitter& Em, MIR::FValueRef SourceUV);

// Emits and returns the local space position (float3) for the requested origin and offset mode.
UE_API MIR::FValueRef EmitLocalPosition(MIR::FEmitter& Em, ELocalPositionOrigin LocalOrigin, EPositionIncludedOffsets IncludedOffsets);

// Emits and returns the world space position for the requested offset mode. 
// Returned type is a float3 (camera-relative variants) or double3 (absolute variants).
UE_API MIR::FValueRef EmitWorldPosition(MIR::FEmitter& Em, EWorldPositionIncludedOffsets WorldPositionShaderOffset);

// Sanitizes to correct float/double type and returns InWorldPosition if it is valid.
// Otherwise emits and returns the world position with appropriate camera relative or absolute origin.
UE_API MIR::FValueRef EmitWorldPositionOrDefault(MIR::FEmitter& Em, MIR::FValueRef InWorldPosition, EPositionOrigin PositionOrigin);

enum class EActorOrObjectPosition
{
	Actor, Object,
};

// Emits and returns the actor's or object's world space position. Returned type is float3
// (CameraRelative) or double3 (Absolute). The HLSL composes
// Get[Previous]<Actor|Object>[Translated]WorldPosition(Parameters) based on emission context
// (previous frame, differential). Object has no previous-frame variant.
UE_API MIR::FValueRef EmitActorOrObjectPosition(MIR::FEmitter& Em, EActorOrObjectPosition Mode, EPositionOrigin Origin);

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

} // MaterialToMIR

#undef UE_API

#endif // WITH_EDITOR
