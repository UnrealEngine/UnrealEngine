// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GaussianSplatCommon.h"
#include "GaussianSplatFormats.h"

#include "StructUtils/SharedStruct.h"
#include "RenderGraphResources.h"
#include "RenderResource.h"

#define UE_API GAUSSIANSPLAT_API

class FGaussianSplatRenderResource : public FRenderResource
{
	using Super = FRenderResource;

public:
	//-TODO: Need to be able to create a placeholder resource for Niagara to feed into
	explicit FGaussianSplatRenderResource(const FBox3f& InBounds, int32 InNumSplats, int32 InSHDegree, EGaussianSplatCoordinateSpace InSHCoordinateSpace, const FSharedStruct& InResourceData);

	// BEGIN: FRenderResource Impl
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	virtual void ReleaseRHI() override;
	// END: FRenderResource Impl

	const FBox3f& GetBounds() const { return Bounds; }
	int32 GetNumSplats() const { return NumSplats; }
	int32 GetSHDegree() const { return SHDegree; }
	EGaussianSplatCoordinateSpace GetSHCoordinateSpace() const { return SHCoordinateSpace; }

	uint32 GetGpuDataStride() const { return GpuDataStride; }

	static UE_API uint64 GetGpuDataStrideForFloatBuffer(int32 SHDimension);

	// Get Cpu accessible data, not guaranteed to be valid
	const FSharedStruct& GetCpuData() const { return ResourceData; }

	// Get Gpu accessible data, only valid on the render thread(s)
	const TRefCountPtr<FRDGPooledBuffer>& GetGpuBuffer() { check(IsInRenderingThread() || IsInParallelRenderingThread()); return GpuBuffer; }

	// Returns a pointer to an empty resource
	// Can be used to bind valid data to the GPU in the case of needing dummy data
	static UE_API TSharedPtr<FGaussianSplatRenderResource> GetEmptyResource();

	// Explicitly releases the empty resource, must be called before RHI shutdown
	// Call from module ShutdownModule() to ensure ordering before RHIExit()
	static void ReleaseEmptyResource();

private:
	// Binds a placeholder buffer
	void InitNullRHI(FRHICommandListBase& RHICmdList);

	FBox3f			Bounds = FBox3f(EForceInit::ForceInit);
	int32			NumSplats = 0;
	int32			SHDegree = 0;
	EGaussianSplatCoordinateSpace SHCoordinateSpace = EGaussianSplatCoordinateSpace::LH_FRU;
	FSharedStruct	ResourceData;

	uint32							GpuDataStride = 0;
	TRefCountPtr<FRDGPooledBuffer>	GpuBuffer;
};

#undef UE_API
