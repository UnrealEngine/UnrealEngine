// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderParameterMacros.h"

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheFieldParameters, RENDERER_API)
	/** Local field data*/
	SHADER_PARAMETER_TEXTURE(Texture3D<float4>, FieldAtlas)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldEntries)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldMomentsBlocks)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldMoments)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, FieldOccupancyMips)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldLeafSlots)
	SHADER_PARAMETER(FVector3f, FieldInvAtlasSize)

	/** Global field data*/
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldGlobalGrid)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, FieldGlobalGridNodes)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, FieldGlobalGridContests)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, FieldGlobalGridLeaves)
	SHADER_PARAMETER(FVector3f, FieldGlobalGridOriginHigh)
	SHADER_PARAMETER(FVector3f, FieldGlobalGridOriginLow)
	SHADER_PARAMETER(float, FieldGlobalGridInvCellSize)
	SHADER_PARAMETER(uint32, FieldGlobalGridResolution)
	SHADER_PARAMETER(uint32, FieldGlobalGridSlotsPerCellLog2)
END_SHADER_PARAMETER_STRUCT()

/** Registered local fields, without a scene's global grid */
RENDERER_API void GetMaterialCacheFieldParameters(FMaterialCacheFieldParameters& OutParameters);
