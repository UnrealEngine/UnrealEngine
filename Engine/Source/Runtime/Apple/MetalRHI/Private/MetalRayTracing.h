// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

// Bindless raw view of a hit group index or vertex buffer. Linked like an SRV, so it follows
// defrag moves, renames and RHIReplaceResources of the buffer.
class FMetalRayTracingGeometryBufferView final : public FMetalResourceViewBase
{
public:
	FMetalRayTracingGeometryBufferView(FMetalDevice& InDevice, FMetalRHIBuffer* InBuffer, uint32 InOffset);
	virtual ~FMetalRayTracingGeometryBufferView() override;

	virtual void UpdateView(FMetalRHICommandContext* Context, const bool bConstructing) override;

	FRHIDescriptorHandle GetBindlessHandle() const
	{
		return BindlessHandle;
	}

private:
	TRefCountPtr<FMetalRHIBuffer> Buffer;
	uint32 Offset;
	FRHIDescriptorHandle BindlessHandle;
};

class FMetalRayTracingGeometry : public FRHIRayTracingGeometry
{
public:
	FMetalRayTracingGeometry(FMetalDevice& InDevice, FRHICommandListBase& RHICmdList, const FRayTracingGeometryInitializer& InInitializer);
	~FMetalRayTracingGeometry();

	// Moves Other's resources into this geometry (see RHIReplaceResources). Like buffers, this geometry keeps its own names and Other is left as a null geometry.
	void TakeOwnership(FMetalRayTracingGeometry& Other);

	// Releases owned resources, leaving this as a null geometry.
	void ReleaseOwnership();

	void ReleaseDescriptors();

	uint64 GetGPUAddress() const;
	
	void RebuildDescriptors();

	using FRHIRayTracingGeometry::Initializer;
	using FRHIRayTracingGeometry::SizeInfo;
	using FRHIRayTracingGeometry::ValidateIndexBufferStride;

	// Per-device-path descriptor storage. Exactly one of these is populated for the lifetime of the
	// geometry (BLAS)
	MTL::PrimitiveAccelerationStructureDescriptor* AccelerationStructureDescriptor = nullptr;
	MTL4::PrimitiveAccelerationStructureDescriptor* AccelerationStructureDescriptorMTL4 = nullptr;

	static constexpr uint32 IndicesPerPrimitive = 3; // Triangle geometry only

	inline FMetalAccelerationStructure* GetAccelerationStructure() const
	{
		return AccelerationStructure;
	}
	
	void SetupHitGroupSystemParameters();
	void ReleaseBindlessHandles();
	
	TArray<FMetalHitGroupSystemParameters> HitGroupSystemParameters;
	
private:
	FMetalDevice& Device;

	FMetalAccelerationStructure* AccelerationStructure = nullptr;
	
	TArray<TUniquePtr<FMetalRayTracingGeometryBufferView>> HitGroupSystemVertexViews;
	TUniquePtr<FMetalRayTracingGeometryBufferView> HitGroupSystemIndexView;
	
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
