// Copyright Epic Games, Inc. All Rights Reserved.

/*==============================================================================
	MetalRayTracing.h: Metal RHI ray tracing definitions.
==============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "MetalResources.h"
#include "RayTracingBuiltInResources.h"

#if METAL_RHI_RAYTRACING

// Forward declarations for MTL4 acceleration-structure descriptor types
namespace MTL4
{
class PrimitiveAccelerationStructureDescriptor;
class AccelerationStructureGeometryDescriptor;
}

struct FMetalHitGroupSystemParameters
{	
	FHitGroupSystemRootConstants RootConstants;
	
	uint32 BindlessHitGroupSystemIndexBuffer;
	uint32 BindlessHitGroupSystemVertexBuffer;
};

class FMetalRayTracingGeometry : public FRHIRayTracingGeometry
{
public:
	FMetalRayTracingGeometry(FMetalDevice& InDevice, FRHICommandListBase& RHICmdList, const FRayTracingGeometryInitializer& InInitializer);
	~FMetalRayTracingGeometry();

	// Moves Other's resources into this geometry (see RHIReplaceResources). Like buffers, this geometry keeps its own names and Other is left as an empty placeholder.
	void TakeOwnership(FMetalRayTracingGeometry& Other);

	// Releases owned resources, leaving this as an empty placeholder (ERayTracingGeometryInitializerType::StreamingDestination).
	void ReleaseOwnership();

	void ReleaseDescriptors();

	uint64 GetGPUAddress() const;
	
	/** FRHIRayTracingGeometry Interface */
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual FRayTracingAccelerationStructureAddress GetAccelerationStructureAddress(uint64 GPUIndex) const final override { return GetGPUAddress(); }
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void RebuildDescriptors();

	void RemoveCompactionRequest();

	using FRHIRayTracingGeometry::Initializer;
	using FRHIRayTracingGeometry::SizeInfo;
	using FRHIRayTracingGeometry::ValidateIndexBufferStride;

	// Per-device-path descriptor storage. Exactly one of these is populated for the lifetime of the
	// geometry (BLAS)
	MTL::PrimitiveAccelerationStructureDescriptor* AccelerationStructureDescriptor = nullptr;
	MTL4::PrimitiveAccelerationStructureDescriptor* AccelerationStructureDescriptorMTL4 = nullptr;

	bool bHasPendingCompactionRequests;
	uint32 CompactionSizeIndex;

	static constexpr uint32 IndicesPerPrimitive = 3; // Triangle geometry only

	inline FMetalAccelerationStructure* GetAccelerationStructure() const
	{
		return AccelerationStructure;
	}
	
	void SetAccelerationStructure(FMetalAccelerationStructure* InBuffer);
	void SetupHitGroupSystemParameters();
	void ReleaseBindlessHandles();
	
	TArray<FMetalHitGroupSystemParameters> HitGroupSystemParameters;
	
private:
	FMetalDevice& Device;

	uint32 AccelerationStructureIndex;
	FMetalAccelerationStructure* AccelerationStructure = nullptr;
	
	TArray<FRHIDescriptorHandle> HitGroupSystemVertexViews;
	FRHIDescriptorHandle HitGroupSystemIndexView;
	
	NS::Array* GeometryDescriptors =  nullptr;
};

class FMetalRayTracingScene : public FRHIRayTracingScene
{
public:
	FMetalRayTracingScene(FMetalDevice& InDevice, FRayTracingSceneInitializer InInitializer);
	virtual ~FMetalRayTracingScene();

	void BindBuffer(FRHIBuffer* InBuffer, uint32 InBufferOffset);
	void BuildAccelerationStructure(
		FMetalRHICommandContext& CommandContext,
		FMetalRHIBuffer* ScratchBuffer, uint32 ScratchOffset,
		FMetalRHIBuffer* InstanceBuffer, uint32 InstanceOffset,
		FMetalRHIBuffer* HitGroupContributionsBuffer, uint32 HitGroupContributionsBufferOffset, 
		uint32 NumInstances);

	inline const FRayTracingSceneInitializer& GetInitializer() const override final { return Initializer; }

	using FRHIRayTracingAccelerationStructure::SizeInfo;
	using FRHIRayTracingScene::ReferencedGeometries;
	using FRHIRayTracingScene::ReferencedBuffers;
	using FRHIRayTracingScene::SetReferencedResources;

	FMetalAccelerationStructure* GetAccelerationStructure()
	{
		check(AccelerationStructureBuffer && AccelerationStructureBuffer->AccelerationStructure);
		return AccelerationStructureBuffer->AccelerationStructure;
	}
	
private:
	friend class FMetalRHICommandContext;

private:
	FMetalDevice& Device;
	
	/** The initializer provided to build the scene. Contains all the free standing stuff that used to be owned by the RT implementation. */
	const FRayTracingSceneInitializer Initializer;

	/** Acceleration Structure for the whole scene. */
	FMetalRHIBuffer* AccelerationStructureBuffer; 
};
#endif // METAL_RHI_RAYTRACING
