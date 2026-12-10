// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalStateCache.h: Metal RHI state cache definitions.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "MetalPipeline.h"
#include "MetalRenderPassDesc.h"
#include "MetalResources.h"
#include "MetalState.h"
#include "MetalTempAllocator.h"
#include "MetalUniformBuffer.h"
#include "Shaders/MetalShaderParameterCache.h"
#include "MetalRHIRenderQuery.h"

class FMetalGraphicsPipelineState;
class FMetalComputeShader;
class FMetalDevice;

namespace RHIValidation
{
	class FTracker;
}

enum EMetalPipelineFlags
{
	EMetalPipelineFlagPipelineState = 1 << 0,
    EMetalPipelineFlagComputeShader = 1 << 5,
    EMetalPipelineFlagRasterMask = 0xF,
    EMetalPipelineFlagComputeMask = 0x30,
    EMetalPipelineFlagMask = 0x3F
};

enum EMetalRenderFlags
{
    EMetalRenderFlagViewport = 1 << 0,
    EMetalRenderFlagFrontFacingWinding = 1 << 1,
    EMetalRenderFlagCullMode = 1 << 2,
    EMetalRenderFlagDepthBias = 1 << 3,
    EMetalRenderFlagScissorRect = 1 << 4,
    EMetalRenderFlagTriangleFillMode = 1 << 5,
    EMetalRenderFlagBlendColor = 1 << 6,
    EMetalRenderFlagDepthStencilState = 1 << 7,
    EMetalRenderFlagStencilReferenceValue = 1 << 8,
    EMetalRenderFlagVisibilityResultMode = 1 << 9,
	EMetalRenderFlagDepthClipMode = 1 << 10,
    EMetalRenderFlagMask = 0x3FF
};

struct FMetalDescriptorHeap;

/**
 * FMetalStateCache:
 *	State cache supporting both MTL::RenderPassDescriptor and MTL4::RenderPassDescriptor
 *	via the FMetalRenderPassDesc wrapper.
 */
class FMetalStateCache
{
public:
	FMetalStateCache(FMetalDevice& Device);
	~FMetalStateCache();
	
	/** Reset cached state for reuse */
	void Reset();
	
	/** Reset bindings between encoders */
	void ResetBindings();

	void SetScissorRect(bool const bEnable, MTL::ScissorRect const& Rect);
	void SetBlendFactor(FLinearColor const& InBlendFactor);
	void SetStencilRef(uint32 const InStencilRef);
	void SetComputeShader(FMetalComputeShader* InComputeShader, const FSpecializationContainerType& InSpecConstants = {});
	bool SetRenderPassInfo(FRHIRenderPassInfo const& InRenderTargets, FMetalQueryBufferRef QueryBuffer);
	void InvalidateRenderTargets(void);
	void SetRenderTargetsActive(bool const bActive);
	void SetViewport(const MTL::Viewport& InViewport);
	void SetViewports(const MTL::Viewport InViewport[], uint32 Count);
	void SetVertexStream(uint32 const Index, const FMetalBufferPtr& Buffer, FMetalBufferData* Bytes, uint32 const Offset, uint32 const Length);
	void SetGraphicsPipelineState(FMetalGraphicsPipelineState* State);
	void BindUniformBuffer(EMetalShaderStages const Freq, uint32 const BufferIndex, FRHIUniformBuffer* BufferRHI);
	
	/*
	 * Monitor if samples pass the depth and stencil tests.
	 * @param Mode Controls if the counter is disabled or monitors passing samples.
	 * @param Offset The offset relative to the occlusion query buffer provided when the command encoder was created.  offset must be a multiple of 8.
	 */
	void SetVisibilityResultMode(MTL::VisibilityResultMode const Mode, NS::UInteger const Offset);
	
#pragma mark - Public Shader Resource Mutators -
	/*
	 * Set a global buffer for the specified shader frequency at the given bind point index.
	 * @param Frequency The shader frequency to modify.
	 * @param Buffer The buffer to bind or nullptr to clear.
	 * @param Bytes The FMetalBufferData to bind or nullptr to clear.
	 * @param Offset The offset in the buffer or 0 when Buffer is nullptr.
	 * @param Length The length of data (caller accounts for Offset) in the buffer or 0 when Buffer is nullptr.
	 * @param Index The index to modify.
	 * @param Usage The resource usage flags.
	 * @param Format The UAV pixel format.
	 * @param ReferencedResources The resources indirectly used by the bound buffer.
	 */
	void SetShaderBuffer(
		EMetalShaderStages const Frequency
		, const FMetalBufferPtr& Buffer
		, FMetalBufferData* const Bytes
		, NS::UInteger const Offset
		, NS::UInteger const Length
		, NS::UInteger const Index
		, MTL::ResourceUsage const Usage
		, EPixelFormat const Format = PF_Unknown
		, NS::UInteger const ElementRowPitch = 0
		, const TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>>& ReferencedResources = {}
	);

#if METAL_RHI_RAYTRACING
	/*
	 * Set a global acceleration structure for the specified shader frequency at the given bind point index.
	 * @param Frequency The shader frequency to modify.
	 * @param AccelerationStructure The acceleration structure to bind or nullptr to clear.
	 * @param Index The index to modify.
	 * @param BLAS The resources indirectly used by the bound buffer.
	 */
	void SetShaderBuffer(EMetalShaderStages const Frequency, FMetalAccelerationStructure* AccelerationStructure, NS::UInteger const Index, TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>> BLAS);
#endif

#if METAL_USE_METAL_SHADER_CONVERTER
	void CacheHeapResidency(MTL::Heap* InHeap, EMetalShaderStages const Frequency);

	void CacheOrSkipResourceResidencyUpdate(MTL::Resource* InResource, EMetalShaderStages const Frequency, bool bReadOnly, bool bForceUseResource = false)
	{
		if (!bIsMetal4Device)
		{
			CacheResourceResidency(InResource, Frequency, bReadOnly, bForceUseResource);
		}
	}

    void IRMakeSRVResident(EMetalShaderStages const Frequency, FMetalShaderResourceView* SRV);
    void IRMakeUAVResident(EMetalShaderStages const Frequency, FMetalUnorderedAccessView* UAV);
    void IRMakeSRVResident(EMetalShaderStages const Frequency, const FMetalResourceViewBase& SRV);
    void IRMakeUAVResident(EMetalShaderStages const Frequency, const FMetalResourceViewBase& UAV);
    void IRMakeTextureResident(EMetalShaderStages const Frequency, MTL::Texture* Texture);
    
    void IRBindUniformBuffer(EMetalShaderStages const Frequency, int32 Index, FMetalUniformBuffer* UB);
    void IRBindPackedUniforms(EMetalShaderStages const Frequency, int32 Index, uint8 const* Bytes, const uint32 Size);

	/*
	 * Write GPU data to ring buffer on CPU, returns the window it was written to
	 * @param Content Data to upload
	 * @param Size Size in bytes
	 */
	FMetalTransientAllocation IRSideUploadToBuffer(void const* Content, uint64 Size);
	
	template<EMetalShaderStages Frequency, MTL::FunctionType FunctionType, typename TEnc>
	void FlushUsedResources(TEnc* Encoder);

    template<class ShaderType, EMetalShaderStages Frequency, MTL::FunctionType FunctionType, typename TEnc>
    void IRBindResourcesToEncoder(ShaderType Shader, TEnc* Encoder);

    template<typename TEnc>
    void IRMapVertexBuffers(TEnc* CommandEncoder, bool bBindForMeshShaders = false);
#endif

	/*
	 * Set a global texture for the specified shader frequency at the given bind point index.
	 * @param Frequency The shader frequency to modify.
	 * @param Texture The texture to bind or nullptr to clear.
	 * @param Index The index to modify.
	 * @param Usage The resource usage flags.
	 */
	void SetShaderTexture(EMetalShaderStages const Frequency, MTL::Texture* Texture, NS::UInteger const Index, MTL::ResourceUsage const Usage);
	
	/*
	 * Set a global sampler for the specified shader frequency at the given bind point index.
	 * @param Frequency The shader frequency to modify.
	 * @param Sampler The sampler state to bind or nullptr to clear.
	 * @param Index The index to modify.
	 */
	void SetShaderSamplerState(EMetalShaderStages const Frequency, FMetalSamplerState* const Sampler, NS::UInteger const Index);
	
	void SetShaderResourceView(EMetalShaderStages ShaderStage, uint32 BindIndex, FMetalShaderResourceView* SRV);
	void SetShaderUnorderedAccessView(EMetalShaderStages ShaderStage, uint32 BindIndex, FMetalUnorderedAccessView* UAV);
	void SetStateDirty(void);
	void SetShaderBufferDirty(EMetalShaderStages const Frequency, NS::UInteger const Index);
	template<typename TEnc> void SetRenderStoreActions(TEnc* CommandEncoder);
	template<typename TEnc> void SetRenderState(TEnc* CommandEncoder);

	template<typename TEnc> void CommitRenderResources(TEnc* Raster, RHIValidation::FTracker* Tracker);
	template<typename TEnc> void CommitComputeResources(TEnc* Compute, RHIValidation::FTracker* Tracker);

#if METAL_USE_METAL_SHADER_CONVERTER
	/**
	 * Like CommitComputeResources(), but writes the top-level argument buffer to transient memory for an indirect
	 * command to bind, instead of binding it. Bindless only, without an overridden descriptor heap.
	 */
	template<typename TEnc> FMetalTransientAllocation BuildComputeTopLevelArgumentBuffer(TEnc* Compute, RHIValidation::FTracker* Tracker);
#endif

	template<typename TEnc> void CommitResourceTable(EMetalShaderStages const Frequency, MTL::FunctionType const Type, TEnc* CommandEncoder);
	void StartRenderPass(const FRHIRenderPassInfo& Info, FMetalQueryBufferRef QueryBuffer, FMetalRenderPassDesc InDesc, bool bInIsParallelContext);
	void EndRenderPass();
	
	FMetalShaderParameterCache& GetShaderParameters(EMetalShaderStages const Stage) { return ShaderParameters[Stage]; }
	FLinearColor const& GetBlendFactor() const { return BlendFactor; }
	uint32 GetStencilRef() const { return StencilRef; }
	FMetalDepthStencilState* GetDepthStencilState() const { return DepthStencilState; }
	FMetalRasterizerState* GetRasterizerState() const { return RasterizerState; }
	FMetalGraphicsPipelineState* GetGraphicsPSO() const { return GraphicsPSO; }
	FMetalComputeShader* GetComputeShader() const { return ComputeShader; }
	CGSize GetFrameBufferSize() const { return FrameBufferSize; }
	FRHIRenderPassInfo const& GetRenderPassInfo() const { return RenderPassInfo; }
	int32 GetNumRenderTargets() { return bHasValidColorTarget ? RenderPassInfo.GetNumColorRenderTargets() : -1; }
	bool GetHasValidRenderTarget() const { return bHasValidRenderTarget; }
	bool GetHasValidColorTarget() const { return bHasValidColorTarget; }
	const MTL::Viewport& GetViewport(uint32 const Index) const { check(Index < ML_MaxViewports); return Viewport[Index]; }
	uint32 GetVertexBufferSize(uint32 const Index);
	uint32 GetRenderTargetArraySize() const { return RenderTargetArraySize; }
	FMetalQueryBufferRef GetVisibilityResultsBuffer() const { return VisibilityResults; }
	bool NeedsToSetRenderTarget(const FRHIRenderPassInfo& RenderPassInfo);
	bool HasValidDepthStencilSurface() const { return IsValidRef(DepthStencilSurface); }

	FMetalRenderPassDesc GetRenderPassDescriptor(void) const { return RenderPassDesc; }
	
	uint32 GetSampleCount(void) const { return SampleCount; }
	FMetalShaderPipeline* GetPipelineState() const;
	EPrimitiveType GetPrimitiveType();
	MTL::VisibilityResultMode GetVisibilityResultMode() { return VisibilityMode; }
	uint32 GetVisibilityResultOffset() { return VisibilityOffset; }
	
	template<typename TEnc> void SetRenderPipelineState(TEnc* CommandEncoder);
    template<typename TEnc> void SetComputePipelineState(TEnc* CommandEncoder);
	
	void ReleaseDescriptor(FMetalRenderPassDesc& Desc);
	void ClearPreviousComputeState();
	
	FMetalDescriptorHeap* OverriddenDescriptorHeap = nullptr;
	void SetOverriddenDescriptorHeap(FMetalDescriptorHeap* InHeap) 
	{ 
		OverriddenDescriptorHeap = InHeap;
	}

	FMetalDescriptorHeap* GetOverriddenDescriptorHeap() const
	{
		return OverriddenDescriptorHeap;
	}

	const FSpecializationContainerType& GetComputeSpecConstants() const
	{
		return ComputeSpecConstants;
	}
	
	void ConditionalUpdateBackBuffer(FMetalSurface& Surface);

	// Resolved per-attachment store actions populated by SetRenderPassInfo during StartRenderPass.
	// The descriptor builder writes MTL::StoreActionUnknown into non-memoryless attachments as a
	// "decide at encoder end" sentinel; these accessors expose the concrete value that the encoder
	// would normally apply at endEncoding time. Used by RHIEndParallelRenderPass to seed the
	// chain's closing CB with the original render pass's intended store actions on Metal 4.
	const MTL::StoreAction* GetColorStoreActions() const { return ColorStore; }
	MTL::StoreAction GetDepthStoreAction() const { return DepthStore; }
	MTL::StoreAction GetStencilStoreAction() const { return StencilStore; }

private:
#if METAL_USE_METAL_SHADER_CONVERTER
	void CacheResourceResidency(MTL::Resource* InResource, EMetalShaderStages const Frequency, bool bReadOnly, bool bForceUseResource);
#endif

	void SetDepthStencilState(FMetalDepthStencilState* InDepthStencilState);
	void SetRasterizerState(FMetalRasterizerState* InRasterizerState);
	
	/** Tracker is the committing context's RHI validation tracker, or null to skip validating uniform buffer resource access. */
	template <class ShaderType>
	void SetResourcesFromTables(ShaderType Shader, CrossCompiler::EShaderStage ShaderStage, RHIValidation::FTracker* Tracker);
	
	void SetViewport(uint32 Index, const MTL::Viewport& InViewport);
	void SetScissorRect(uint32 Index, bool const bEnable, MTL::ScissorRect const& Rect);
    
    void Validate();
    bool ValidateFunctionBindings(FMetalShaderPipeline* Pipeline, EMetalShaderFrequency Frequency, uint8 SideTableIndex);

private:

	void EnsureTextureAndType(EMetalShaderStages Stage, uint32 Index, const TMap<uint8, uint8>& TexTypes) const;
	
private:
#pragma mark - Private Type Declarations -
	struct FMetalBufferBinding
	{
		FMetalBufferBinding() : Bytes(nullptr), Offset(0), Length(0), Usage((MTL::ResourceUsage)0), ReferencedResources{} {}
		/** The bound buffers or nullptr. */
		FMetalBufferPtr Buffer = nullptr;
		/** Optional bytes buffer used instead of an FMetalBuffer */
		FMetalBufferData* Bytes = nullptr;
		/** The bound buffer offsets or 0. */
        NS::UInteger Offset;
		/** The bound buffer lengths or 0. */
        NS::UInteger Length;
		/** The bound buffer element row pitch or 0 */
        NS::UInteger ElementRowPitch;
		/** The bound buffer usage or 0 */
		MTL::ResourceUsage Usage;
#if METAL_RHI_RAYTRACING
		/** The bound acceleration structure or nullptr. */
		FMetalAccelerationStructure* AccelerationStructure = nullptr;
#endif // METAL_RHI_RAYTRACING
		/** The resources referenced by this binding (e.g. BLAS referenced by a TLAS) */
		TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>> ReferencedResources;
	};
	
	/** A structure of arrays for the current buffer binding settings. */
	struct FMetalBufferBindings
	{
		FMetalBufferBindings() : Bound(0) {}
		/** The bound buffers/bytes or nullptr. */
		FMetalBufferBinding Buffers[ML_MaxBuffers];
		/** The pixel formats for buffers bound so that we emulate [RW]Buffer<T> type conversion */
		EPixelFormat Formats[ML_MaxBuffers];
		/** A bitmask for which buffers were bound by the application where a bit value of 1 is bound and 0 is unbound. */
		uint32 Bound;
	};
	
	/** A structure of arrays for the current texture binding settings. */
	struct FMetalTextureBindings
	{
		FMetalTextureBindings() : Bound(0) { FMemory::Memzero(Usage); }
		/** The bound textures or nullptr. */
		MTL::Texture* Textures[ML_MaxTextures];
		/** The bound texture usage or 0 */
		MTL::ResourceUsage Usage[ML_MaxTextures];
		/** A bitmask for which textures were bound by the application where a bit value of 1 is bound and 0 is unbound. */
		FMetalTextureMask Bound;

		void ResetBound()
		{
			for (uint32 Index = 0; Index < ML_MaxTextures; ++Index)
			{
				Textures[Index] = nullptr;
				Usage[Index] = MTL::ResourceUsage(0);
			}
			Bound = 0;
		}
	};
	
	/** A structure of arrays for the current sampler binding settings. */
	struct FMetalSamplerBindings
	{
		FMetalSamplerBindings() : Bound(0) {}
		/** The bound sampler states or nullptr. */
		MTL::SamplerState* Samplers[ML_MaxSamplers];
		/** A bitmask for which samplers were bound by the application where a bit value of 1 is bound and 0 is unbound. */
		uint16 Bound;
	};
    
private:
	void InternalResetStageBindings();
	
	FMetalDevice& Device;

	const bool bIsMetal4Device;
	
	FMetalShaderParameterCache ShaderParameters[EMetalShaderStages::Num];

	// Metal actions for one attachment, derived from the RHI actions and the bound surfaces.
	struct FAttachmentActions
	{
		MTL::LoadAction Load = MTL::LoadActionDontCare;
		MTL::StoreAction Store = MTL::StoreActionDontCare;
		MTL::Texture* ResolveTexture = nullptr;
		bool bMemoryless = false;
	};

	// State accumulated across the attachments of one SetRenderPassInfo call.
	struct FRenderPassSetup
	{
		FMetalRenderPassDesc RenderPass;
		MTL::StoreAction ColorStore[MaxSimultaneousRenderTargets];
		MTL::StoreAction DepthStore = MTL::StoreActionUnknown;
		MTL::StoreAction StencilStore = MTL::StoreActionUnknown;
		uint8 ArrayTargets = 0;
		uint8 BoundTargets = 0;
		uint32 ArrayRenderLayers = UINT_MAX;
		bool bFrameBufferSizeSet = false;
	};

	FAttachmentActions ResolveAttachmentActions(const FMetalSurface& Target, const FMetalSurface* ResolveTarget, ERenderTargetLoadAction LoadAction, ERenderTargetStoreAction StoreAction, bool bSingleSampleStoreIfUsed, const TCHAR* AttachmentName) const;
	static void ApplyAttachmentActions(MTL::RenderPassAttachmentDescriptor* Attachment, MTL::Texture* Texture, const FAttachmentActions& Actions, uint32 Level, uint32 Slice, bool bIsTexture3D);
	bool SetupColorAttachment(FRenderPassSetup& Setup, uint32 Index, const FRHIRenderPassInfo::FColorEntry& Entry);
	void SetupDepthStencilAttachments(FRenderPassSetup& Setup, const FRHIRenderPassInfo::FDepthStencilEntry& Entry);
	void AccumulateFrameBufferSize(FRenderPassSetup& Setup, uint32 Width, uint32 Height);

	uint32 SampleCount;

	TArray<TRefCountPtr<FRHIUniformBuffer>> ActiveUniformBuffers;
	FRHIUniformBuffer* BoundUniformBuffers[EMetalShaderStages::Num][ML_MaxBuffers];
	
	/** Bitfield for which uniform buffers are dirty */
	uint32 DirtyUniformBuffers[EMetalShaderStages::Num];
	
	/** Vertex attribute buffers */
	FMetalBufferBinding VertexBuffers[MaxVertexElementCount];
	
	/** Bound shader resource tables. */
	FMetalBufferBindings ShaderBuffers[EMetalShaderStages::Num];
	FMetalTextureBindings ShaderTextures[EMetalShaderStages::Num];
	FMetalSamplerBindings ShaderSamplers[EMetalShaderStages::Num];
	
	MTL::StoreAction ColorStore[MaxSimultaneousRenderTargets];
    MTL::StoreAction DepthStore;
    MTL::StoreAction StencilStore;
		
#if METAL_USE_METAL_SHADER_CONVERTER
    static constexpr uint32 TopLevelABNumEntry = METAL_MAX_BUFFERS + 1; // One slot per buffer index (0..METAL_MAX_BUFFERS-1) plus one for the static sampler VA
    uint64 CBVTable[EMetalShaderStages::Num][TopLevelABNumEntry];
	
	IRRuntimeVertexBuffer VertexBufferVAs[31];
	
	TStaticArray<TSet<MTL::Heap*>, EMetalShaderStages::Num> HeapsUsedByStage;
	TStaticArray<TSet<MTL::Resource*>, EMetalShaderStages::Num> RWResourcesByStage;
	TStaticArray<TSet<MTL::Resource*>, EMetalShaderStages::Num> ROResourcesByStage;
#endif

	FMetalQueryBufferRef VisibilityResults;
    MTL::VisibilityResultMode VisibilityMode;
	NS::UInteger VisibilityOffset;

	TRefCountPtr<FMetalDepthStencilState> DepthStencilState;
	TRefCountPtr<FMetalRasterizerState> RasterizerState;
	TRefCountPtr<FMetalGraphicsPipelineState> GraphicsPSO;
	TRefCountPtr<FMetalComputeShader> ComputeShader;
	TRefCountPtr<FMetalComputeShader> PreviousComputeShader;
	FMetalShaderPipelinePtr PreviousComputePipeline;
	FSpecializationContainerType ComputeSpecConstants;
	
	uint32 StencilRef;
	
	FLinearColor BlendFactor;
	CGSize FrameBufferSize;
	
	uint32 RenderTargetArraySize;

    MTL::Viewport Viewport[ML_MaxViewports];
    MTL::ScissorRect Scissor[ML_MaxViewports];
	
	uint32 ActiveViewports;
	uint32 ActiveScissors;
	
	FRHIRenderPassInfo RenderPassInfo;
	FTextureRHIRef ColorTargets[MaxSimultaneousRenderTargets];
	FTextureRHIRef ResolveTargets[MaxSimultaneousRenderTargets];
	FTextureRHIRef DepthStencilSurface;
	FTextureRHIRef DepthStencilResolve;

	FMetalRenderPassDesc RenderPassDesc;
	uint32 RasterBits;
	uint8 PipelineBits;
	bool bIsRenderTargetActive;
	bool bHasValidRenderTarget;
	bool bHasValidColorTarget;
	bool bIsParallelContext = false;
};

/**
 * TMetalRenderPassDescriptorPool:
 *	Template pool for MTL::RenderPassDescriptor and MTL4::RenderPassDescriptor.
 *	Both descriptor types share the same attachment types (MTL::RenderPassColorAttachmentDescriptor, etc.)
 */
template<typename RenderPassDescType>
class TMetalRenderPassDescriptorPool
{
public:
	TMetalRenderPassDescriptorPool()
	{}

	~TMetalRenderPassDescriptorPool()
	{}

	RenderPassDescType* CreateDescriptor()
	{
		RenderPassDescType* Desc = Cache.Pop();
		if (!Desc)
		{
			Desc = RenderPassDescType::alloc()->init();
			check(Desc);
		}
		return Desc;
	}

	void ReleaseDescriptor(FMetalDevice& Device, RenderPassDescType* Desc);

private:
	TLockFreePointerListLIFO<RenderPassDescType> Cache;
};

using FMetalRenderPassDescriptorPool = TMetalRenderPassDescriptorPool<MTL::RenderPassDescriptor>;
using FMetal4RenderPassDescriptorPool = TMetalRenderPassDescriptorPool<MTL4::RenderPassDescriptor>;

inline FMetalRenderPassDescriptorPool& GetMetal3RenderPassDescriptorPool()
{
	static FMetalRenderPassDescriptorPool sSelf;
	return sSelf;
}

inline FMetal4RenderPassDescriptorPool& GetMetal4RenderPassDescriptorPool()
{
	static FMetal4RenderPassDescriptorPool sSelf;
	return sSelf;
}

// Template accessor for getting the appropriate pool based on RenderPassDescriptor type
template<typename RenderPassDescType>
TMetalRenderPassDescriptorPool<RenderPassDescType>& GetRenderPassDescriptorPool();

template<>
inline TMetalRenderPassDescriptorPool<MTL::RenderPassDescriptor>& GetRenderPassDescriptorPool<MTL::RenderPassDescriptor>()
{
	return GetMetal3RenderPassDescriptorPool();
}

template<>
inline TMetalRenderPassDescriptorPool<MTL4::RenderPassDescriptor>& GetRenderPassDescriptorPool<MTL4::RenderPassDescriptor>()
{
	return GetMetal4RenderPassDescriptorPool();
}

/**
 * FMetalRenderPassDescriptorPool:
 *	Unified pool interface that returns FMetalRenderPassDesc wrappers.
 *	Internally uses the templated pools for Metal 3 and Metal 4 descriptors.
 */
class FMetalUnifiedRenderPassDescriptorPool
{
public:
	FMetalRenderPassDesc CreateDescriptor(bool bMetal4)
	{
		if (bMetal4)
		{
			return FMetalRenderPassDesc::CreateMetal4(GetMetal4RenderPassDescriptorPool().CreateDescriptor());
		}
		else
		{
			return FMetalRenderPassDesc::CreateMetal3(GetMetal3RenderPassDescriptorPool().CreateDescriptor());
		}
	}

	void ReleaseDescriptor(FMetalDevice& Device, FMetalRenderPassDesc& Desc)
	{
		if (Desc.IsValid())
		{
			if (Desc.IsMetal4())
			{
				GetMetal4RenderPassDescriptorPool().ReleaseDescriptor(Device, Desc.GetMetal4());
			}
			else
			{
				GetMetal3RenderPassDescriptorPool().ReleaseDescriptor(Device, Desc.GetMetal3());
			}
			Desc.Reset();
		}
	}
};

inline FMetalUnifiedRenderPassDescriptorPool& GetUnifiedRenderPassDescriptorPool()
{
	static FMetalUnifiedRenderPassDescriptorPool sSelf;
	return sSelf;
}
