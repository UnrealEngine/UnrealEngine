// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "ShaderParameterStruct.h"
#include "WaterViewDataDefinitions.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Misc/TVariant.h"

/** Dense RT candidates form an implicit grid of 8x8-texel tiles. Bounds use texel coordinates relative to the target origin. */
BEGIN_SHADER_PARAMETER_STRUCT(FWaterInputRenderTargetTileCullParameters, )
	SHADER_PARAMETER(FIntPoint, CandidateTileMin)
	SHADER_PARAMETER(FIntPoint, CandidateTileCount)
	SHADER_PARAMETER(uint32, TilesPerSide)
	SHADER_PARAMETER(FVector4f, InputBounds)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutTileIndices)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutGenerateArgs)
END_SHADER_PARAMETER_STRUCT()

/** Atlas candidates are resident pages for one zone. Tile bounds use the atlas's translated world space. */
BEGIN_SHADER_PARAMETER_STRUCT(FWaterInputAtlasTileCullParameters, )
	RDG_BUFFER_ACCESS(CandidateArgs, ERHIAccess::IndirectArgs)
	SHADER_PARAMETER(uint32, InOwnerViewKey)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, InHashTablePayload)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InAtlasPageToSlot)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InZonePageCount)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InZonePageList)
	SHADER_PARAMETER(uint32, InZonePageListStride)
	SHADER_PARAMETER(uint32, InZoneIndex)
	SHADER_PARAMETER(uint32, InAtlasPageCapacity)
	SHADER_PARAMETER(float, InPageAnchorExtent)
	/** Shape page resolution including the gutter; must exceed WATER_SHAPE_PAGE_GUTTER. Unused for normals pages. */
	SHADER_PARAMETER(uint32, InPageResTotal)
	SHADER_PARAMETER_ARRAY(FVector4f, InLadderGridAnchors, [WATER_MAX_ANCHOR_LODS])
	SHADER_PARAMETER(FVector4f, InputBounds)
	SHADER_PARAMETER(uint32, OutputTileOffset)
	SHADER_PARAMETER(uint32, OutputArgsOffset)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutTileIndices)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutGenerateArgs)
END_SHADER_PARAMETER_STRUCT()

/** Borrowed resources for one input cull. The caller allocates candidate capacity and initializes the output arguments.
 *  Overrides may reject candidates but must append each survivor at most once. WaterInputTileCull.ush preserves the destination's output contract. */
struct FWaterInputTileCullData
{
	/** Exactly one destination's parameters. Dense arguments start at {0, 1, 1, 0}; atlas slots start at {0, GroupsPerPage, 1, 0}. */
	TVariant<FWaterInputRenderTargetTileCullParameters, FWaterInputAtlasTileCullParameters> Parameters;

	/** Byte offset into the atlas candidate indirect-argument buffer. */
	uint32 CandidateArgsOffset = 0;

	/** Convert custom geometry with (WorldPosition - WorldOrigin) / WorldUnitsPerCullUnit, subtracting in double precision. */
	FVector2D WorldOrigin = FVector2D::ZeroVector;

	/** Dense RTs use texel size; atlases use 1 because their culling coordinates are translated world units. */
	double WorldUnitsPerCullUnit = 1.0;
};
