// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MIR/MIRCommon.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

class FMaterial;

#if WITH_EDITOR

namespace MIR
{

// Module-lifetime sidecar (stored in FModule::UserData()) that carries material cache tag layouts from emit-time
// through analysis and into HLSL backend generation. FTextureUniform itself stays layout-free; the layout is
// recovered here. This mirrors the role of FHLSLMaterialTranslator's transient MaterialCacheTags map.
struct FMaterialCacheTranslationData
{
	// Layout per tag stack index, kept parallel to FUniformExpressionSet::MaterialCacheTagStacks. Filled at emit time by
	// FEmitter::MaterialCacheRegisterTagStack (the ABuffer FType spelling and the backend externs both need the stack
	// index before analysis), consumed by the backend per-tag HLSL generator (the MIR port of
	// FHLSLMaterialTranslator::GenerateMaterialCacheSource).
	TArray<FMaterialCacheTagLayout> StackLayouts;

	// Tag stack index for each deduped MaterialCacheVirtualTexture FTextureUniform value. The analyzer arm copies this
	// onto FTextureUniform::Analysis_UniformIndex. We do not write Analysis_UniformIndex at emit time because it feeds
	// the emitter's value dedup key, and mutating it there would merge or split values incorrectly.
	TMap<FValue const*, int32> UniformStackIndices;

	// Write-path ABuffer value per tag stack index (nullptr means the tag has no writer node in this material).
	// Consumed by Step_FinalizeMaterialCacheOutputs to emit one aggregated MaterialCache custom-output group.
	TArray<FValue*> PendingCustomOutputs;

	// Failed writes must report even when none of the node's sample outputs are used.
	TArray<FValue*> PendingErrors;
};

// Returns the tag stack index recorded at emit time for the given MaterialCacheVirtualTexture uniform value, or
// INDEX_NONE if the value was not registered. The analyzer copies this onto FTextureUniform::Analysis_UniformIndex
// (see the comment on FMaterialCacheTranslationData::UniformStackIndices for why this is deferred to analysis).
int32 MaterialCacheGetUniformTagStackIndex(FModule& Module, FValue const* Uniform);

namespace MaterialCache
{

// How a sampled attribute decodes from its layer's raw float4 sample.
enum class EAttributeDecodeOp : uint8
{
	// Plain component slice of the layer sample.
	None,

	// Two stored components, decoded via OctahedronToUnitVector(v * 2 - 1) into a float3 normal.
	// Used when the layer stores world space normals (FMaterialCacheLayer::bWorldSpaceNormals).
	OctahedralNormal,

	// Two stored components, decoded via UnpackMaterialCacheTSNormal(v) into a float3 normal. Used when the layer
	// stores tangent space normals. That helper applies its own * 2 - 1, so the caller passes the raw stored value.
	TangentSpaceNormal,

	// The whole float4 layer sample, decoded via VirtualTextureUnpackBaseColorYCoCg into a float3 color.
	BaseColorYCoCg,
};

// Decode plan for one attribute of a tag layout. This is the data form of the per-identity cases in the generated
// UnpackMaterialCacheABuffer_<N> (which stays live for the runtime Load path), letting the material graph decode its
// sampled attributes with explicit IR instead. The two must be kept in lockstep case-for-case, both are the inverse
// of StoreMaterialCacheABufferPixel_<N>.
struct FAttributeDecode
{
	// Layer the attribute is stored in, INDEX_NONE when the attribute is not part of the layout.
	int32 LayerIndex = INDEX_NONE;

	// First stored component of the attribute within the layer (ignored for BaseColorYCoCg).
	int32 SwizzleOffset = 0;

	// Number of stored components to slice (ignored for BaseColorYCoCg).
	int32 StoredComponentCount = 0;

	EAttributeDecodeOp Op = EAttributeDecodeOp::None;
};

// Returns how to decode Attribute from its layer's raw sample.
FAttributeDecode GetAttributeDecode(FMaterialCacheTagLayout const& Layout, EMaterialCacheAttribute Attribute);

// Generates the per-tag material cache HLSL (the MIR port of FHLSLMaterialTranslator::GenerateMaterialCacheSource) into
// the material_cache_types|common|pass template slots. Emits nothing (three empty slots) unless the material samples the
// cache or is the default material. Called once from FMaterialIRToHLSLTranslation::Run.
void GenerateHLSL(FMaterial const* Material, FModule const* Module, TMap<FString, FString>& OutParameters);

} // namespace MaterialCache

} // namespace MIR

#endif // WITH_EDITOR
