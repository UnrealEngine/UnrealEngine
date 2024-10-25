// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RayTracingInstance.h"

#if RHI_RAYTRACING

struct FMeshBatch;
class FPrimitiveSceneProxy;
class FSceneViewFamily;

enum class ERayTracingInstanceMaskType : uint8
{
	// General mask type for primary and secondary rays
	Opaque,
	Translucent,

	// Mask types for shadow rays
	OpaqueShadow,
	TranslucentShadow,
	ThinShadow,

	// Geometry specific ray types
	HairStrands,

	// Special purpose ray types
	FirstPersonWorldSpaceRepresentation,
	FarField,

	// path tracing specific mask type
	VisibleInPrimaryRay,
	VisibleInIndirectRay
};

/** MeshCommands mode shares the same status for ray tracing view mask mode*/
enum class ERayTracingViewMaskMode : uint8
{
	RayTracing,
	PathTracing,
	LightMapTracing,
};

uint8 ComputeRayTracingInstanceMask(ERayTracingInstanceMaskType MaskType, ERayTracingViewMaskMode MaskMode);

/** Compute the mask based on blend mode for different ray tracing mode*/
RENDERER_API uint8 BlendModeToRayTracingInstanceMask(const EBlendMode BlendMode, bool bIsDitherMasked, bool bCastShadow, ERayTracingViewMaskMode MaskMode);


//-------------------------------------------------------
//	Build Instance mask and flags (if needed)
//-------------------------------------------------------

// Build mask and flags without modification of RayTracingInstance
FRayTracingMaskAndFlags BuildRayTracingInstanceMaskAndFlags(const FRayTracingInstance& Instance, const FPrimitiveSceneProxy& PrimitiveSceneProxy);

//-------------------------------------------------------
//	FRayTracingMeshCommand related mask setup and update
//-------------------------------------------------------
class FRayTracingMeshCommand;
enum class ERayTracingPrimitiveFlags : uint8;
class FMaterial;

void SetupRayTracingMeshCommandMaskAndStatus(FRayTracingMeshCommand& MeshCommand, const FMeshBatch& MeshBatch, const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	const FMaterial& MaterialResource, ERayTracingViewMaskMode MaskMode);

#endif