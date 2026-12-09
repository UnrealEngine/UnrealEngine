// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalEncoderCommon.h: Shared, non-virtual base for the Metal command encoders.

	FMetalEncoderCommon holds the state and helpers common to FMetal3CommandEncoder
	and FMetal4CommandEncoder. It is NOT polymorphic — the version-specific operation
	methods live on the concrete encoders, monomorphized via TMetalRHICommandContext<TEnc>.
	The concretes inherit this purely for code reuse.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "MetalBuffer.h"
#include "MetalPipeline.h"
#include "MetalProfiler.h"
#include "MetalCounterSampler.h"
#include "MetalRenderPassDesc.h"

class FMetalCommandBuffer;
class FMetalCommandQueueBase;
class FMetal3CommandQueue;
class FMetal4CommandQueue;
class FMetalGraphicsPipelineState;
class FMetalDevice;
class FMetalRHICommandContext;
class FMetalShaderPipeline;
typedef TSharedPtr<FMetalShaderPipeline, ESPMode::ThreadSafe> FMetalShaderPipelinePtr;

@class FMetalCommandBufferDebug;

/**
 * Position of a render encoder in a suspend/resume chain
 */
enum class EMetal4RenderEncoderChainPosition : uint8
{
	Standalone,             // No suspend, no resume — Metal 4 baseline (current default behaviour)
	Suspending,             // First child of a parallel chain (encoder ends in a suspended state)
	ResumingAndSuspending,  // Middle child of a parallel chain (resumes prior, suspends to next)
	Resuming,               // Parent-injected closer at end of chain (resumes only)
};

enum class EMetal4TimestampStage
{
	Top,
	Bottom
};

struct FMetalCommandData
{
	enum class Type
	{
		DrawPrimitive,
		DrawPrimitiveIndexed,
		DrawPrimitivePatch,
		DrawPrimitiveIndirect,
		DrawPrimitiveIndexedIndirect,
		Dispatch,
		DispatchIndirect,
		Num,
	};
	struct DispatchIndirectArgs
	{
        MTL::Buffer* ArgumentBuffer;
		NS::UInteger ArgumentOffset;
	};
	Type CommandType;
	union
	{
		MTL::DrawPrimitivesIndirectArguments Draw;
        MTL::DrawIndexedPrimitivesIndirectArguments DrawIndexed;
        MTL::DrawPatchIndirectArguments DrawPatch;
		MTL::DispatchThreadgroupsIndirectArguments Dispatch;
		DispatchIndirectArgs DispatchIndirect;
	};
	FString ToString() const;
};

/** A structure of arrays for the current buffer binding settings. */
struct FMetalBufferBindings
{
	/** Side-table wrapper object to allow us to use Set*Bytes. */
	FMetalBufferData* SideTable;
	FMetalBufferPtr Buffers[ML_MaxBuffers];
	TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>> ReferencedResources[ML_MaxBuffers];
#if METAL_RHI_RAYTRACING
	/** The bound acceleration structure or nullptr. */
	MTLAccelerationStructurePtr AccelerationStructure[ML_MaxBuffers];
#endif // METAL_RHI_RAYTRACING
	FMetalBufferData* Bytes[ML_MaxBuffers];
	/** The bound buffer offsets or 0. */
	NS::UInteger Offsets[ML_MaxBuffers];
	/** The usage mask for the bound resource or 0 */
	MTL::ResourceUsage Usage[ML_MaxBuffers];
	/** The bound buffer constants */
	struct FSizeConstants
	{
		union
		{
			uint32 	Length;
			uint32 	Swizzle;
		};
		uint32 Format;
		uint32 ElementRowPitch;
	};
	FSizeConstants Lengths[ML_MaxBuffers + ML_MaxTextures];
	/** A bitmask for which buffers were bound by the application where a bit value of 1 is bound and 0 is unbound. */
	uint32 Bound;

	bool bHasTextureSwizzles;

	void SetBufferMetaData(NS::UInteger Index, NS::UInteger Length, NS::UInteger Format, NS::UInteger ElementRowPitch)
	{
		Lengths[Index].Length = Length;
		Lengths[Index].Format = Format;
		Lengths[Index].ElementRowPitch = ElementRowPitch;
	}
	void SetTextureSwizzle(NS::UInteger Index, uint8 (&Swizzle)[4])
	{
		FMemory::Memcpy(&Lengths[ML_MaxBuffers + Index].Swizzle, Swizzle, sizeof(Swizzle));
		Lengths[ML_MaxBuffers + Index].Format = 0;
		Lengths[ML_MaxBuffers + Index].ElementRowPitch = 0;
		bHasTextureSwizzles = true;
	}

	void ResetBoundResources()
	{
		uint32 Mask = Bound;
		while (Mask)
		{
			const uint32 Index = __builtin_ctz(Mask);
			Mask &= ~(1u << Index);

			Buffers[Index] = nullptr;
#if METAL_RHI_RAYTRACING
			AccelerationStructure[Index] = nullptr;
#endif
		}
	}

	void ResetExtraData()
	{
		FMemory::Memzero(&Lengths[0], sizeof(FSizeConstants) * ML_MaxBuffers);

		if (bHasTextureSwizzles)
		{
			FMemory::Memzero(&Lengths[ML_MaxBuffers], sizeof(FSizeConstants) * ML_MaxTextures);
			bHasTextureSwizzles = false;
		}
	}

	void ResetReferencedResources()
	{
		for (uint32 Index = 0; Index < ML_MaxBuffers; ++Index)
		{
			ReferencedResources[Index].Reset();
		}
	}
};

class FMetalEncoderCommon
{
public:
	FMetalEncoderCommon(FMetalDevice& InDevice);

	/** Non-virtual destructor — never deleted through this type, reuse only. */
	~FMetalEncoderCommon() = default;

	FMetalCommandBuffer* GetCommandBuffer() { return CommandBuffer; }

	/** @returns The number of encoded passes in the command buffer. */
	uint32 NumEncodedPasses(void) const { return EncoderNum; }

	bool IsParallelEncoding() const { return bIsParallelEncoding; }

	/**
	 * Set the render pass store actions, call after SetRenderPassDescriptor but before EndEncoding.
	 */
	void SetRenderPassStoreActions(MTL::StoreAction const* const ColorStore, MTL::StoreAction const DepthStore, MTL::StoreAction const StencilStore);

	/** Push/pop the shared debug-group stack. The concretes also push/pop on the active encoder. */
	void PushDebugGroup(NS::String* String);
	void PopDebugGroup(void);

	void SignalEvent(MTLEventPtr Event, uint32_t SignalCount) {}
	void WaitForEvent(MTLEventPtr Event, uint32_t SignalCount) {}
	void SignalSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount) {}
	void WaitForSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount) {}

	void FlushBarriers(bool bResetAfterFlush = true) {}

	/** Get the internal ring-buffer used for temporary allocations. */
	FMetalSubBufferRing& GetRingBuffer(void);

#pragma mark - Protected Member Variables -
protected:
	FMetalDevice& Device;

	FMetalCommandBuffer* CommandBuffer = nullptr;

	// Shared by both concretes: Metal 3 for all binding state, Metal 4 for side tables,
	// binding metadata and texture swizzles.
	FMetalBufferBindings ShaderBuffers[int(MTL::FunctionTypeObject)+1];

	MTL::StoreAction ColorStoreActions[MaxSimultaneousRenderTargets];
	MTL::StoreAction DepthStoreAction;
	MTL::StoreAction StencilStoreAction;

	FMetalSubBufferRing RingBuffer;

	TArray<NS::String*> DebugGroups;

	TSet<FMetalBufferPtr> ActiveBuffers;

	TMap<MTL::Resource*, MTL::ResourceUsage> ResourceUsage;

	uint32 EncoderNum;
	bool bIsParallelEncoding = false;

#pragma mark - Protected Helper Methods -
protected:
	/** Initialize shader buffer bindings */
	void InitShaderBuffers();

	/** Release shader buffer bindings */
	void ReleaseShaderBuffers();

	/** Reset shader buffer bindings */
	void ResetShaderBuffers();

	/** Reset store actions to unknown */
	void ResetStoreActions();

	/** Clear shader buffers after encoding ends */
	void ClearShaderBuffersAfterEncoding();

	/** Release + empty the retained debug-group stack. Shared tail of the concretes' Reset/Release. */
	void ReleaseDebugGroups();
};
