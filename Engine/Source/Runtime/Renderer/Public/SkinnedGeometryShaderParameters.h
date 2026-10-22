// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ShaderParameterMacros.h"
#include "SkinnedGeometry.h"

namespace UE::SkinnedGeometry
{
	BEGIN_SHADER_PARAMETER_STRUCT(FShaderParameters, RENDERER_API)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SkinnedGeometryVertices)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SkinnedGeometryStates)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, SkinnedGeometryPositions)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, SkinnedGeometryPreviousPositions)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, SkinnedGeometryTangents)
		SHADER_PARAMETER(uint32, SkinnedGeometrySource)
		SHADER_PARAMETER(uint32, SkinnedGeometryPrimitiveId)
		SHADER_PARAMETER(uint32, SkinnedGeometryLODIndex)
		SHADER_PARAMETER(uint32, SkinnedGeometryVertexFactoryFlags)
		SHADER_PARAMETER(uint32, SkinnedGeometryNumStateRanges)
		SHADER_PARAMETER(uint32, SkinnedGeometryFirstStateWord)
		SHADER_PARAMETER(uint32, SkinnedGeometryHasTangents)
	END_SHADER_PARAMETER_STRUCT()

	/** Parameters for SkinnedGeometry.ush; an invalid geometry binds defaults that resolve no geometry. */
	RENDERER_API FShaderParameters GetShaderParameters(FRDGBuilder& GraphBuilder, const FSkinnedGeometry& Geometry);
}
