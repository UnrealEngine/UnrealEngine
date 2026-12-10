// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/MathFwd.h"
#include "Templates/IsUECoreType.h"
#include "HAL/Platform.h"
#include "UniformBuffer.h"

class FRHICommandListBase;
struct FCustomPrimitiveData;
struct FPrimitiveUniformShaderParametersBuilder;

DECLARE_UNIFORM_BUFFER_STRUCT(FPrimitiveUniformShaderParameters, RENDERSCENE_API)

/** 
 * Base class for a resource allocated from a FMeshElementCollector with AllocateOneFrameResource, which the collector releases.
 * This is useful for per-frame structures which are referenced by a mesh batch given to the FMeshElementCollector.
 */
class FOneFrameResource
{
public:

	virtual ~FOneFrameResource() = default;
};

class FDynamicPrimitiveUniformBuffer : public FOneFrameResource
{
public:
	ENGINE_API FDynamicPrimitiveUniformBuffer();
	// FDynamicPrimitiveUniformBuffer is non-copyable
	FDynamicPrimitiveUniformBuffer(const FDynamicPrimitiveUniformBuffer&) = delete;
	ENGINE_API virtual ~FDynamicPrimitiveUniformBuffer();

	TUniformBuffer<FPrimitiveUniformShaderParameters> UniformBuffer;

	ENGINE_API void Set(FRHICommandListBase& RHICmdList, FPrimitiveUniformShaderParametersBuilder& Builder);

	ENGINE_API void Set(
		FRHICommandListBase& RHICmdList,
		const FMatrix& LocalToWorld,
		const FMatrix& PreviousLocalToWorld,
		const FVector& ActorPositionWS, 
		const FBoxSphereBounds& WorldBounds,
		const FBoxSphereBounds& LocalBounds,
		const FBoxSphereBounds& PreSkinnedLocalBounds,
		bool bReceivesDecals,
		bool bHasPrecomputedVolumetricLightmap,
		bool bOutputVelocity,
		const FCustomPrimitiveData* CustomPrimitiveData);

	ENGINE_API void Set(
		FRHICommandListBase& RHICmdList,
		const FMatrix& LocalToWorld,
		const FMatrix& PreviousLocalToWorld,
		const FBoxSphereBounds& WorldBounds,
		const FBoxSphereBounds& LocalBounds,
		const FBoxSphereBounds& PreSkinnedLocalBounds,
		bool bReceivesDecals,
		bool bHasPrecomputedVolumetricLightmap,
		bool bOutputVelocity,
		const FCustomPrimitiveData* CustomPrimitiveData);

	ENGINE_API void Set(
		FRHICommandListBase& RHICmdList,
		const FMatrix& LocalToWorld,
		const FMatrix& PreviousLocalToWorld,
		const FBoxSphereBounds& WorldBounds,
		const FBoxSphereBounds& LocalBounds,
		const FBoxSphereBounds& PreSkinnedLocalBounds,
		bool bReceivesDecals,
		bool bHasPrecomputedVolumetricLightmap,
		bool bOutputVelocity);

	/** Pass-through implementation which calls the overloaded Set function with LocalBounds for PreSkinnedLocalBounds. */
	ENGINE_API void Set(
		FRHICommandListBase& RHICmdList,
		const FMatrix& LocalToWorld,
		const FMatrix& PreviousLocalToWorld,
		const FBoxSphereBounds& WorldBounds,
		const FBoxSphereBounds& LocalBounds,
		bool bReceivesDecals,
		bool bHasPrecomputedVolumetricLightmap,
		bool bOutputVelocity);
};
