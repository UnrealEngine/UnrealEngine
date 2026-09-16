// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
    MetalInclude.h: MetalCPP Includes
=============================================================================*/

#pragma once

#include <cstdint>

#include <Foundation/Foundation.hpp>
#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>

namespace MTL
{
    static const NS::UInteger ResourceCpuCacheModeShift        = 0;
    static const NS::UInteger ResourceStorageModeShift         = 4;
    static const NS::UInteger ResourceHazardTrackingModeShift  = 8;
    static const NS::UInteger ResourceCpuCacheModeMask        = 0xfUL << ResourceCpuCacheModeShift;
    static const NS::UInteger ResourceStorageModeMask         = 0xfUL << ResourceStorageModeShift;
    static const NS::UInteger ResourceHazardTrackingModeMask  = 0x1UL << ResourceHazardTrackingModeShift;
}

// MTL Pointer types
typedef NS::SharedPtr<MTL::CommandBuffer> MTLCommandBufferPtr;
typedef NS::SharedPtr<MTL::Texture> MTLTexturePtr;
typedef NS::SharedPtr<MTL::Buffer> MTLBufferPtr;
typedef NS::SharedPtr<MTL::AccelerationStructure> MTLAccelerationStructurePtr;

typedef NS::SharedPtr<MTL::Heap> MTLHeapPtr;

typedef NS::SharedPtr<MTL::TextureDescriptor> MTLTextureDescriptorPtr;
typedef NS::SharedPtr<MTL::VertexDescriptor> MTLVertexDescriptorPtr;
typedef NS::SharedPtr<MTL::RenderCommandEncoder> MTLRenderCommandEncoderPtr;
typedef NS::SharedPtr<MTL::ParallelRenderCommandEncoder> MTLParallelRenderCommandEncoderPtr;
typedef NS::SharedPtr<MTL::ComputeCommandEncoder> MTLComputeCommandEncoderPtr;
typedef NS::SharedPtr<MTL::BlitCommandEncoder> MTLBlitCommandEncoderPtr;
typedef NS::SharedPtr<MTL::AccelerationStructureCommandEncoder> MTLAccelerationStructureCommandEncoderPtr;

typedef NS::SharedPtr<MTL::RenderPipelineDescriptor> MTLRenderPipelineDescriptorPtr;
typedef NS::SharedPtr<MTL::MeshRenderPipelineDescriptor> MTLMeshRenderPipelineDescriptorPtr;
typedef NS::SharedPtr<MTL::ComputePipelineDescriptor> MTLComputePipelineDescriptorPtr;
typedef NS::SharedPtr<MTL::TileRenderPipelineDescriptor> MTLTileRenderPipelineDescriptorPtr;

typedef NS::SharedPtr<MTL::RenderPipelineState> MTLRenderPipelineStatePtr;
typedef NS::SharedPtr<MTL::ComputePipelineState> MTLComputePipelineStatePtr;

typedef NS::SharedPtr<MTL::RenderPipelineReflection> MTLRenderPipelineReflectionPtr;
typedef NS::SharedPtr<MTL::ComputePipelineReflection> MTLComputePipelineReflectionPtr;

typedef NS::SharedPtr<MTL::Library> MTLLibraryPtr;
typedef NS::SharedPtr<MTL::Function> MTLFunctionPtr;

typedef NS::SharedPtr<MTL::Event> MTLEventPtr;
typedef NS::SharedPtr<MTL::SharedEvent> MTLSharedEventPtr;

// Metal 4
typedef NS::SharedPtr<MTL4::CommandBuffer> MTL4CommandBufferPtr;

typedef NS::SharedPtr<MTL4::RenderCommandEncoder> MTL4RenderCommandEncoderPtr;
typedef NS::SharedPtr<MTL4::ComputeCommandEncoder> MTL4ComputeCommandEncoderPtr;

typedef NS::SharedPtr<MTL4::ArgumentTable> MTL4ArgumentTablePtr;
typedef NS::SharedPtr<MTL::ResidencySet> MTLResidencySetPtr;

namespace NS
{
    inline bool operator == (const Range& A, const Range& B)
    {
        return A.location == B.location && A.length == B.length;
    }
}

// Runtime support for @autoreleasepool, specified in the clang ARC ABI and exported by
// libobjc (see libobjc.tbd in the SDK). Apple does not ship objc-internal.h, so declare them.
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* Handle);

class FMTLScopedAutoreleasePool
{
public:
    FMTLScopedAutoreleasePool()
    {
        if (Depth++ == 0)
        {
            PoolHandle = objc_autoreleasePoolPush();
        }
    }

    ~FMTLScopedAutoreleasePool()
    {
        if (--Depth == 0)
        {
            objc_autoreleasePoolPop(PoolHandle);
        }
    }

    FMTLScopedAutoreleasePool(const FMTLScopedAutoreleasePool&) = delete;
    FMTLScopedAutoreleasePool& operator=(const FMTLScopedAutoreleasePool&) = delete;
    FMTLScopedAutoreleasePool(FMTLScopedAutoreleasePool&&) = delete;
    FMTLScopedAutoreleasePool& operator=(FMTLScopedAutoreleasePool&&) = delete;

private:
    void* PoolHandle = nullptr;
    static thread_local int32_t Depth;
};

inline thread_local int32_t FMTLScopedAutoreleasePool::Depth = 0;

#define MTL_SCOPED_AUTORELEASE_POOL const FMTLScopedAutoreleasePool MTLAutoreleaseScope;
