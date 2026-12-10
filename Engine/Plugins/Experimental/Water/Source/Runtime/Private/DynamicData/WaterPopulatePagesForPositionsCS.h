// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "DynamicData/WaterRenderData.h"

// Compute shader that inserts tiles for a set of translated-world positions (each tagged with a water zone) into the hash table.
// One thread per position; idempotent (already-present tiles are skipped).
class FWaterPopulatePagesForPositionsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterPopulatePagesForPositionsCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterPopulatePagesForPositionsCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, InOwnerViewKey)
		SHADER_PARAMETER(uint32, InOwnerViewIndex)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, InPositions)
		SHADER_PARAMETER(uint32, InNumPositions)
		SHADER_PARAMETER(float, InPageExtentLOD0)
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterLadderGridAnchorParameters, LadderGridAnchors)
		SHADER_PARAMETER(uint32, InAtlasPageCapacity)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutAtlasArgs)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, RWHashTable)
		SHADER_PARAMETER(uint32, HashTableSize)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, OutHashTablePayload)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutSlotToAtlasPage)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutAtlasPageToSlot)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutZonePageCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutZonePageList)
		SHADER_PARAMETER(uint32, InZonePageListStride)
	END_SHADER_PARAMETER_STRUCT()
};
