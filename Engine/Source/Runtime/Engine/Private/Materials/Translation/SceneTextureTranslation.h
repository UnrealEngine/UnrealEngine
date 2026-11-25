// Copyright Epic Games, Inc. All Rights Reserved.

// Translation of the screen textures the renderer provides: scene textures, user scene textures, scene color and depth,
// the decal buffer and the path tracing buffer.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "Materials/MaterialSharedPrivate.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRValues.h"

class FMaterialEmitter;
enum EDBufferTextureId : int;
enum EPathTracingBufferTextureId : int;
enum ESceneTextureId : int;

namespace MaterialTranslation
{

// The type of the scene textures, FSceneTexture, an object whose HLSL is its id.
MIR::FType GetSceneTextureType();

// The scene texture Id, an object EmitSceneTextureSample and EmitSceneTextureViewSize read.
MIR::FValueRef EmitSceneTexture(FMaterialEmitter& Em, ESceneTextureId Id);

// The user scene texture Name: the texture post process materials write and read by name.
MIR::FValueRef EmitUserSceneTexture(FMaterialEmitter& Em, FName Name);

// The scene texture SceneTexture at UV, a viewport UV, the pixel's if null (float4), filtered bilinearly if bFiltered.
// bClamped also clamps the pixel's UV, for lower resolution user scene textures.
MIR::FValueRef EmitSceneTextureSample(FMaterialEmitter& Em, MIR::FValueRef SceneTexture, MIR::FValueRef UV, bool bFiltered, bool bClamped);

// The size of the view of SceneTexture in pixels, then its inverse (float4). Doesn't read the texture.
MIR::FValueRef EmitSceneTextureViewSize(FMaterialEmitter& Em, MIR::FValueRef SceneTexture);

// The scene color (float4), scene depth (float) or scene depth below water (float, FallbackDepth where there is no
// water) at UV: a viewport UV, or an offset fraction from the pixel's screen position if bOffsetFraction; the pixel's if
// null.
MIR::FValueRef EmitSceneColorSample(FMaterialEmitter& Em, MIR::FValueRef UV, bool bOffsetFraction);
MIR::FValueRef EmitSceneDepthSample(FMaterialEmitter& Em, MIR::FValueRef UV, bool bOffsetFraction);
MIR::FValueRef EmitSceneDepthWithoutWaterSample(FMaterialEmitter& Em, MIR::FValueRef UV, bool bOffsetFraction, MIR::FValueRef FallbackDepth);

// The scene depth at the pixel's screen-aligned position (float).
MIR::FValueRef EmitPixelSceneDepth(FMaterialEmitter& Em);

// The decal buffer texture Id at UV, a viewport UV, the pixel's if null (float4).
MIR::FValueRef EmitDBufferTextureSample(FMaterialEmitter& Em, EDBufferTextureId Id, MIR::FValueRef UV);

// The path tracing buffer texture Id at UV, the pixel's if null (float4). Post process materials only.
MIR::FValueRef EmitPathTracingBufferTextureSample(FMaterialEmitter& Em, EPathTracingBufferTextureId Id, MIR::FValueRef UV);

// The UV a lookup of SceneTexture (a scene texture, or constant 0 for the view rect) reads at. UV is a viewport UV, or
// an offset fraction from the pixel's screen position if bOffsetFraction; null for the pixel's UV. Viewport UVs and
// offsets are clamped to the view; bClamped also clamps the pixel's UV, for lower resolution user scene textures.
MIR::FValueRef EmitSceneTextureUV(FMaterialEmitter& Em, MIR::FValueRef SceneTexture, MIR::FValueRef UV, bool bOffsetFraction, bool bClamped = false);

// An int that marks the scene texture custom HLSL reads through Ref as used, for an unused argument of its function.
MIR::FValueRef EmitCustomHLSLSceneTextureUse(FMaterialEmitter& Em, const UE::MaterialTranslatorUtils::FCustomHLSLSceneTextureRef& Ref);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
