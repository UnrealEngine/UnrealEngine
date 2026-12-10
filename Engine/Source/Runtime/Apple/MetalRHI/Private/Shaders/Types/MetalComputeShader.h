// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalComputeShader.h: Metal RHI Compute Shader Class Definition.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "Shaders/Types/Templates/MetalBaseShader.h"
#include "Templates/UniquePtr.h"


//------------------------------------------------------------------------------

#pragma mark - Metal RHI Compute Shader Class

class FMetalComputePipelineState : public FRHIComputePipelineState
{
public:
	FMetalComputePipelineState(FRHIComputeShader* InComputeShader, const FSpecializationContainerType& InSpecConstants)
		: FRHIComputePipelineState(InComputeShader)
		, SpecializationConstants(InSpecConstants)
	{
	}

	const FSpecializationContainerType& GetSpecializationConstants() const { return SpecializationConstants; }

private:
	FSpecializationContainerType SpecializationConstants;
};

class FMetalDevice;
class FMetalComputeShader : public TMetalBaseShader<FRHIComputeShader, SF_Compute>
{
public:
	FMetalComputeShader(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc, MTLLibraryPtr InLibrary);

	/** With bAllowFailure, a failed compile returns null instead of being fatal. */
	FMetalShaderPipelinePtr GetPipeline(const FSpecializationContainerType& SpecConstants = {}, bool bAllowFailure = false);

	/**
	 * Indirect command buffer variant for native bundle dispatch, compiled on first use. Cached apart from GetPipeline(),
	 * under its own lock, never harvested into the binary archive, and resident while cached. Returns nullptr if it
	 * failed to compile or the shader's objects were released; the caller then sends the bundle to the per-record loop.
	 */
	FMetalShaderPipelinePtr GetIndirectCommandBufferPipeline();

	/**
	 * Returns the indirect command buffer variant if it is built, without waiting. Otherwise starts one background
	 * build and returns nullptr, so the caller takes the per-record loop.
	 */
	FMetalShaderPipelinePtr GetIndirectCommandBufferPipelineIfReady();

	// thread group counts
	int32 NumThreadsX;
	int32 NumThreadsY;
	int32 NumThreadsZ;

#if METAL_RHI_RAYTRACING
	/** Meta-data for function table binding indexes (UINT32_MAX if unavailable). */
	FMetalRayTracingHeader RayTracingBindings;
#endif // METAL_RHI_RAYTRACING

private:
	/** Compiles a pipeline without touching the caches. A failed compile returns null if bAllowFailure is set, and is fatal otherwise. */
	TUniquePtr<FMetalShaderPipeline> CreatePipeline(const FSpecializationContainerType& SpecConstants, bool bSupportIndirectCommandBuffers, bool bAllowFailure);

	std::atomic<bool> bIndirectCommandBufferPipelineRequested = false;
};
