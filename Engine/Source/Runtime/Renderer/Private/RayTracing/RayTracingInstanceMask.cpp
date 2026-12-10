// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RayTracingInstanceMask.h"

#if RHI_RAYTRACING

#include "DataDrivenShaderPlatformInfo.h"
#include "RayTracingDefinitions.h"
#include "PathTracingDefinitions.h"
#include "PrimitiveSceneProxy.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshPassProcessor.h"
#include "ScenePrivate.h"
#include "Rendering/NaniteResources.h"

uint8 BlendModeToRayTracingInstanceMask(const EBlendMode BlendMode, bool bIsDitherMasked, bool bCastShadow, ERayTracingType RayTracingType)
{
	return 0xFF; // No longer used by anything, just return any valid mask
}

namespace {

/** Util struct and function to derive mask related info from scene proxy*/
struct FSceneProxyRayTracingMaskInfo
{
	bool bVisibleToCamera = false;
	bool bVisibleToShadow = false;
	bool bVisibleToIndirect = false;
	bool bVisibleToReflections = false;
	bool bIsFirstPersonWorldSpaceRepresentation = false;
};

FSceneProxyRayTracingMaskInfo GetSceneProxyRayTracingMaskInfo(const FPrimitiveSceneProxy& PrimitiveSceneProxy)
{
	FSceneProxyRayTracingMaskInfo MaskInfo = {};

	if (PrimitiveSceneProxy.IsRayTracingFarField())
	{
		MaskInfo.bVisibleToCamera = true;
		MaskInfo.bVisibleToShadow = true;
		MaskInfo.bVisibleToIndirect = true;
	}
	else if (PrimitiveSceneProxy.IsDrawnInGame())
	{
		MaskInfo.bVisibleToCamera = true;
		MaskInfo.bVisibleToShadow = true;
		MaskInfo.bVisibleToIndirect = PrimitiveSceneProxy.AffectsDynamicIndirectLighting();
	}
	else
	{
		MaskInfo.bVisibleToCamera = false;
		MaskInfo.bVisibleToShadow = PrimitiveSceneProxy.CastsHiddenShadow();
		MaskInfo.bVisibleToIndirect = PrimitiveSceneProxy.AffectsIndirectLightingWhileHidden();
	}

	MaskInfo.bVisibleToReflections = MaskInfo.bVisibleToIndirect && PrimitiveSceneProxy.IsVisibleInReflections();
	MaskInfo.bIsFirstPersonWorldSpaceRepresentation = PrimitiveSceneProxy.IsFirstPersonWorldSpaceRepresentation();

	return MaskInfo;
}

} // anonymous namespace

void SetupRayTracingMeshCommand(FRayTracingMeshCommand& MeshCommand, const FMeshBatch& MeshBatch, const FMaterial& MaterialResource)
{
	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;

	MeshCommand.bCastRayTracedShadows = MeshBatch.CastRayTracedShadow && MaterialResource.CastsRayTracedShadows() && !IsAdditiveBlendMode(MaterialResource);
	MeshCommand.bOpaque = IsOpaqueBlendMode(MaterialResource);
	MeshCommand.bAlphaMasked = IsMaskedBlendMode(MaterialResource); // Used by Lumen only
	MeshCommand.bDitherMasked = MaterialResource.IsDitherMasked();
	MeshCommand.bIsTranslucent = IsTranslucentBlendMode(MaterialResource);
	MeshCommand.bDecal = MaterialResource.IsDeferredDecal();
	MeshCommand.bIsSky = MaterialResource.IsSky();
	MeshCommand.bTwoSided = MaterialResource.IsTwoSided() || MeshBatch.bDisableBackfaceCulling || MeshBatch.bForceTwoSidedInRayTracing;
	MeshCommand.bNaniteRayTracing = VertexFactory->GetType()->SupportsNaniteRendering();
	MeshCommand.bProceduralPrimitive = VertexFactory->GetType()->SupportsRayTracingProceduralPrimitive() && FDataDrivenShaderPlatformInfo::GetSupportsRayTracingProceduralPrimitive(GMaxRHIShaderPlatform);

	// MeshBatch.ReverseCulling is generally not what we want as the value could be set including the transform's orientation.
	// This is because cached mesh commands are shared with rasterization.
	// For ray tracing, only the user decision of wanting reversed culling matters, so the flag is derived from FPrimitiveSceneProxy::IsCullingReversedByComponent() when setting up the instance later.
}

FRayTracingInstanceMaskAndFlags ComputeRayTracingInstanceMaskAndFlags(
	const FRayTracingCachedMeshCommandFlags& CachedMeshCommandFlags,
	bool bNaniteRayTracing,
	bool bIsHairStrands,
	const FPrimitiveSceneProxy& PrimitiveSceneProxy,
	ERayTracingType RayTracingType)
{
	const FSceneProxyRayTracingMaskInfo MaskInfo = GetSceneProxyRayTracingMaskInfo(PrimitiveSceneProxy);
	// combine CachedMeshCommandFlags and MaskInfo.bVisibleToShadow before calculating bForceOpaque and InstanceMask for hair strands below
	const bool bAllSegmentsCastShadow = MaskInfo.bVisibleToShadow && CachedMeshCommandFlags.bAllSegmentsCastShadow;
	const bool bAnySegmentsCastShadow = MaskInfo.bVisibleToShadow && CachedMeshCommandFlags.bAnySegmentsCastShadow;

	FRayTracingInstanceMaskAndFlags MaskAndFlags;

	if (RayTracingType == ERayTracingType::RayTracing)
	{
		// Raytracing (Lumen, Megalights, Legacy RT passes)

		// RayTracing treats dithered masked materials the same as regular masked materials for speed
		const bool bIsOpaque = CachedMeshCommandFlags.bAnySegmentsOpaque || CachedMeshCommandFlags.bAnySegmentsAlphaMasked || CachedMeshCommandFlags.bAnySegmentsDitherMasked;
		const bool bCastOpaqueShadow = CachedMeshCommandFlags.bAnySegmentsOpaqueCastShadow || CachedMeshCommandFlags.bAnySegmentsAlphaMaskedCastShadow || CachedMeshCommandFlags.bAnySegmentsDitherMaskedCastShadow;

		const bool bIsTranslucent = CachedMeshCommandFlags.bAnySegmentsTranslucent;
		const bool bCastTranslucentShadow = CachedMeshCommandFlags.bAnySegmentsTranslucentCastShadow;


		// First check for single-bit cases
		if (bIsHairStrands)
		{
			// TODO: We could potentially get rid of this bit if we assume that hair strands are represented by a procedural primitive
			// In this case, control over including hair vs. not in raytracing can be done through RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES instead like the path tracer does
			// NOTE: can't currently distinguish between various visibility cases for hair
			if (MaskInfo.bVisibleToCamera || MaskInfo.bVisibleToIndirect || MaskInfo.bVisibleToReflections)
			{
				MaskAndFlags.Mask |= RAY_TRACING_MASK_HAIR_STRANDS;
			}

			// Put hair into the more expensive non-opaque path even though hair is opaque so that hair is not visible to basic RT shadows
			if (bAnySegmentsCastShadow)
			{
				MaskAndFlags.Mask |= RAY_TRACING_MASK_NON_OPAQUE_SHADOW;
			}
		}
		else if (MaskInfo.bIsFirstPersonWorldSpaceRepresentation)
		{
            // Tag world space representations of first person meshes so rays originating from first person meshes can skip them.
            // We currently only support opaque world space representations of first person objects, so set the mask to 0 otherwise.
			if ((bIsOpaque && (MaskInfo.bVisibleToCamera || MaskInfo.bVisibleToIndirect)) || (bCastOpaqueShadow && bAnySegmentsCastShadow))
			{
				MaskAndFlags.Mask |= RAY_TRACING_MASK_OPAQUE_FP_WORLD_SPACE;
			}
		}
		else
		{
			// ordinary geometry, can handle a few more cases

			if (MaskInfo.bVisibleToCamera)
			{
				MaskAndFlags.Mask |= bIsOpaque      ? RAY_TRACING_MASK_OPAQUE      : 0;
				MaskAndFlags.Mask |= bIsTranslucent ? RAY_TRACING_MASK_TRANSLUCENT : 0;
			}

			if (bAnySegmentsCastShadow)
			{
				MaskAndFlags.Mask |= bCastOpaqueShadow      ? RAY_TRACING_MASK_OPAQUE_SHADOW     : 0;
				MaskAndFlags.Mask |= bCastTranslucentShadow ? RAY_TRACING_MASK_NON_OPAQUE_SHADOW : 0;
			}

			if (MaskInfo.bVisibleToIndirect)
			{
				MaskAndFlags.Mask |= bIsOpaque      ? RAY_TRACING_MASK_OPAQUE_GI   : 0;
				MaskAndFlags.Mask |= bIsTranslucent ? RAY_TRACING_MASK_TRANSLUCENT : 0; // NOTE: not GI specific
			}

			if (MaskInfo.bVisibleToReflections)
			{
				MaskAndFlags.Mask |= bIsOpaque      ? RAY_TRACING_MASK_OPAQUE_REFLECTION : 0;
				MaskAndFlags.Mask |= bIsTranslucent ? RAY_TRACING_MASK_TRANSLUCENT       : 0; // NOTE: not Reflection specific
			}
		}
	}
	else
	{
		// Path Tracing and Lightmap case

		// It is possible for a primitive to have both opaque segments and translucent segments, so it is possible to be flagged as both at the same time
		const bool bIsOpaque      = CachedMeshCommandFlags.bAnySegmentsOpaque || CachedMeshCommandFlags.bAnySegmentsAlphaMasked;
		const bool bIsTranslucent = CachedMeshCommandFlags.bAnySegmentsDitherMasked || CachedMeshCommandFlags.bAnySegmentsTranslucent;

		if (MaskInfo.bVisibleToCamera)
		{
			MaskAndFlags.Mask |= bIsOpaque      ? PATHTRACER_MASK_CAMERA_OPAQUE      : 0;
			MaskAndFlags.Mask |= bIsTranslucent ? PATHTRACER_MASK_CAMERA_TRANSLUCENT : 0;
		}

		if (bAnySegmentsCastShadow)
		{
			// Pathtracer always uses AHS for shadows, so doesn't need to distinguish between opaque and translucent
			MaskAndFlags.Mask |= PATHTRACER_MASK_SHADOW;
		}
		if (MaskInfo.bVisibleToIndirect)
		{
			MaskAndFlags.Mask |= bIsOpaque      ? PATHTRACER_MASK_INDIRECT_OPAQUE      : 0; 
			MaskAndFlags.Mask |= bIsTranslucent ? PATHTRACER_MASK_INDIRECT_TRANSLUCENT : 0;
		}
		if (MaskInfo.bVisibleToReflections)
		{
			MaskAndFlags.Mask |= bIsOpaque      ? PATHTRACER_MASK_REFLECTION_OPAQUE      : 0; 
			MaskAndFlags.Mask |= bIsTranslucent ? PATHTRACER_MASK_REFLECTION_TRANSLUCENT : 0;
		}

		// Hide hair-strands from the SSS Random walk
		MaskAndFlags.Mask |= bIsHairStrands ? 0 : PATHTRACER_MASK_SSS_RANDOM_WALK;

		// Path tracer does not support first person meshes, so hide them for now
		if (MaskInfo.bIsFirstPersonWorldSpaceRepresentation)
		{
			MaskAndFlags.Mask = 0;
		}
	}

	// Run AHS for alpha masked and meshes with only some sections casting shadows, which require per mesh section filtering in AHS
	// HairStrands should never run AHS
	const bool bForceOpaque = bIsHairStrands || (CachedMeshCommandFlags.bAllSegmentsOpaque && (bAllSegmentsCastShadow || !bAnySegmentsCastShadow));
	if (bForceOpaque)
	{
		MaskAndFlags.Flags |= ERayTracingInstanceFlags::ForceOpaque;
	}
	if (CachedMeshCommandFlags.bTwoSided)
	{
		MaskAndFlags.Flags |= ERayTracingInstanceFlags::TriangleCullDisable;
	}
	if (PrimitiveSceneProxy.IsCullingReversedByComponent())
	{
		MaskAndFlags.Flags |= ERayTracingInstanceFlags::TriangleCullReverse;
	}
	if (bNaniteRayTracing)
	{
		MaskAndFlags.Flags |= ERayTracingInstanceFlags::NaniteRayTracing;
	}

	return MaskAndFlags;
}

bool IsInstanceMaskTranslucent(uint8 InstanceMask, bool bIsHairStrands, ERayTracingType RayTracingType)
{
	if (bIsHairStrands)
	{
		return false;
	}
	// For the current type of raytracing, what bits denote an opaque surface?
	uint8 OpaqueMask = 0;
	if (RayTracingType == ERayTracingType::RayTracing)
	{
		check((InstanceMask & RAY_TRACING_MASK_HAIR_STRANDS) == 0);
		OpaqueMask = RAY_TRACING_MASK_OPAQUE | RAY_TRACING_MASK_OPAQUE_GI | RAY_TRACING_MASK_OPAQUE_SHADOW | RAY_TRACING_MASK_OPAQUE_REFLECTION | RAY_TRACING_MASK_OPAQUE_FP_WORLD_SPACE;
	}
	else
	{
		OpaqueMask = PATHTRACER_MASK_CAMERA_OPAQUE | PATHTRACER_MASK_INDIRECT_OPAQUE | PATHTRACER_MASK_REFLECTION_OPAQUE | PATHTRACER_MASK_SHADOW;
	}

	// If the object has none of the "opaque" bits set, we can consider it translucent
	// This is not the same as testing for "translucent" bits being set, because meshes may have a mix of opaque and translucent sections
	return InstanceMask != 0 && (InstanceMask & OpaqueMask) == 0;
}

#endif
