// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIFwd.h"
#include "RenderGraphFwd.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"

class FRDGBuilder;
struct FStaticMeshLODResources;

namespace PCGUnwrapMesh
{
	/** Per-texel mesh attribute written by the unwrap pixel shader. */
	enum class EMeshAttribute : uint8
	{
		/** RGB = local-space vertex position minus FUnwrapParams::PositionOffset, interpolated to the texel; alpha = 1 marks "covered". */
		LocalPosition = 0,

		/** Coverage mask. Writes 1 on every channel so the mask is readable from any RT format (R8, R16F, RGBA, ...). */
		Mask = 1,

		/** RGB = interpolated, renormalized local-space vertex normal (smooth shading normal); alpha = 1 marks "covered". */
		VertexNormal = 2,

		/** RGB = local-space face normal of the rasterized triangle (faceted), oriented to the vertex normal's hemisphere; alpha = 1 marks "covered". */
		GeometricNormal = 3,

		Num,
	};

	/** Inputs for a single mesh-to-texture unwrap draw. */
	struct FUnwrapParams
	{
		FBufferRHIRef PositionBufferRHI;
		FBufferRHIRef TexCoordBufferRHI;
		FBufferRHIRef TangentBufferRHI;
		FBufferRHIRef IndexBufferRHI;
		uint32 NumVerts = 0;
		uint32 NumTris = 0;
		uint32 NumTexCoords = 1;
		uint32 UVChannelIndex = 0;
		bool bFullPrecisionUVs = true;
		bool bHighPrecisionTangents = false;
		EMeshAttribute Attribute = EMeshAttribute::LocalPosition;
		FIntPoint Resolution = FIntPoint::ZeroValue;

		/** Subtracted from local positions before they are written. Keeps the written values small for meshes far from their origin, so they survive low precision formats. */
		FVector3f PositionOffset = FVector3f::ZeroVector;

		PCGCOMPUTE_API void InitFromLOD(const FStaticMeshLODResources& LOD);
	};

	/** Check params are valid for rendering and log errors if not. */
	PCGCOMPUTE_API bool ValidateParams(const FUnwrapParams& Params);

	/** True if the attribute is a unit direction, so any post-process that blends texels (e.g. dilation padding) must renormalize. */
	PCGCOMPUTE_API bool IsDirectionAttribute(EMeshAttribute Attribute);

	/**
	 * Adds an RDG raster pass that draws the input mesh into OutputTexture, with triangles placed in UV space
	 * (UV mapped to clip space). The pixel shader writes the selected mesh attribute at every covered texel.
	 */
	PCGCOMPUTE_API bool AddUnwrapMeshPass(FRDGBuilder& GraphBuilder, FRDGTextureRef OutputTexture, const FUnwrapParams& Params);
}
