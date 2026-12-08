// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ResourceArray.h"
#include "Serialization/LargeMemoryData.h"
#include "RHI.h"
#include "RHITypes.h"
#include "Async/TaskGraphInterfaces.h"
#include "WebGPUShaderResources.h"

#include <webgpu/webgpu_cpp.h>

struct Rect;

PRAGMA_DISABLE_DEPRECATION_WARNINGS

struct FWebGPUGlobals
{
	wgpu::Instance Instance;
	wgpu::Device Device;
	wgpu::Queue Queue;
	wgpu::Adapter Adapter;
	
	TArray<wgpu::Buffer> BuffersToDelete[4];
	TArray<wgpu::Texture> TexturesToDelete[4];
	int FrameNum=0;

	uint32 BackBufferSizeX;
	uint32 BackBufferSizeY;


	float VPMinX = 0, VPMinY = 0, VPMinZ = 0;
	float VPWidth = 1, VPHeight = 1, VPMaxZ = 1;
	uint32 ScMinX = 0, ScMinY = 0;
	uint32 ScWidth = 0xFFFFFFFF, ScHeight = 0xFFFFFFFF;

	// Match the D3D12 maximum of 16 constant buffers per shader stage.
	enum { MAX_UNIFORM_BUFFERS_PER_SHADER_STAGE = 16 };

	// Track the currently bound uniform buffers.
	class FWebGPUUniformBuffer* BoundUniformBuffers[SF_NumStandardFrequencies][MAX_UNIFORM_BUFFERS_PER_SHADER_STAGE] = {};

	// Bit array to track which uniform buffers have changed since the last draw call.
	uint16 DirtyUniformBuffers[SF_NumStandardFrequencies] = {};
};
extern FWebGPUGlobals WebGPUGlobals;





template<class T>
struct TWebGPUResourceTraits
{
};

template<typename TRHIType>
static FORCEINLINE typename TWebGPUResourceTraits<TRHIType>::TConcreteType* ResourceCast(TRHIType* Resource)
{
	return static_cast<typename TWebGPUResourceTraits<TRHIType>::TConcreteType*>(Resource);
}

static inline class FWebGPUTexture* ResourceCast(FRHITexture* Resource)
{
	return Resource ? static_cast<class FWebGPUTexture*>(Resource->GetTextureBaseRHI()) : nullptr;
}

class FWebGPUBuffer : public FRHIBuffer
{
public:
	FWebGPUBuffer(FRHIBufferDesc const& Desc, FRHIResourceCreateInfo* Info);
	FWebGPUBuffer(const FRHIBufferCreateDesc& CreateDesc);

	~FWebGPUBuffer();
	
	void* Lock(uint32 Size, uint32 Offset, EResourceLockMode LockMode);
	void Unlock();

	
	wgpu::Buffer GetBufferForWrite();
	wgpu::Buffer GetBufferForRead();
	
	FTCHARToUTF8 DebugName;
private:
	void* LockedPointer;
	uint32 LockedSize;
	uint32 LockedOffset;
	
	uint8 Current;
	uint8 Num;
	wgpu::Buffer Buffers[4];
	wgpu::BufferDescriptor BufferDesc;
};

class FWebGPUUniformBuffer : public FRHIUniformBuffer
{
public:
	FWebGPUUniformBuffer(const void* Contents, const FRHIUniformBufferLayout* Layout, EUniformBufferUsage Usage, EUniformBufferValidation Validation);
	~FWebGPUUniformBuffer();
	
	void Update(FRHICommandListBase* RHICmdList, const void* Contents, EUniformBufferValidation Validation);
	void UpdateResourceTable(const FRHIUniformBufferLayout& InLayout, const void* Contents, int32 NumResources);
	
	wgpu::Buffer Buffer;
	
	FTCHARToUTF8 DebugName;
};

class FWebGPUViewport : public FRHIViewport
{
public:
	FWebGPUViewport(const char* CanvasName, const FRHIViewportCreateDesc& CreateDesc);
	~FWebGPUViewport();

	void End(wgpu::CommandEncoder& Encoder, bool bPresent);

	void Resize(int SizeX, int SizeY, bool bIsFullscreen);
	void Reconfigure(const FRHIViewportDesc& NewDesc);
	FWebGPUTexture* FindOrCreateViewportTexture();

	wgpu::Surface Surface; // "Swapchain"

#if ENABLE_WEBGPU_DEVTOOLS
	wgpu::Texture OffscreenColorTexture;
	wgpu::TextureView OffscreenColorView;
#endif
	// @todo is this needed?
	wgpu::TextureView CanvasDepthStencilView;

	const char* CanvasName;
	TRefCountPtr<FWebGPUTexture> BackBuffers[3];
};

class FWebGPUTexture : public FRHITexture
{
public:
	// wraps the swapchain
	FWebGPUTexture(wgpu::Surface Surface, const FRHITextureCreateDesc& InDesc);
	FWebGPUTexture(const FRHITextureCreateDesc& InDesc);
	~FWebGPUTexture();

	void* GetTextureBaseRHI() override final { return this; }
	void* GetNativeResource() const override final { return TextureView.Get(); }

	void* Lock(uint32 MipIndex, uint32 ArrayIndex, EResourceLockMode LockMode, uint32& DestStride, uint64* OutLockedByteCount);
	void Unlock(uint32 MipIndex, uint32 ArrayIndex);
	void UploadMips(int FirstMip, int NumMips, void** MipData);

	wgpu::Texture Texture;
	wgpu::TextureView TextureView;
	bool bNeedsDestroyTexture;
	bool bIsRenderTarget;
	bool bIsDepthStencil;
	bool bHasStencil;
	
	wgpu::TextureViewDimension TextureViewDimension;

	FTCHARToUTF8 DebugName;

private:
	struct
	{
		TMap<uint64, void*> LockedMips;

		inline bool IsEmpty() const
		{
			return LockedMips.IsEmpty();
		}

		inline uint64 GetKey(uint32 MipIndex, uint32 ArrayIndex) const
		{
			return uint64(MipIndex) << 32 | ArrayIndex;
		}

		inline bool IsLocked(uint32 MipIndex, uint32 ArrayIndex) const
		{
			const uint64 Key = GetKey(MipIndex, ArrayIndex);
			return LockedMips.Contains(Key);
		}

		inline void*& Lock(uint32 MipIndex, uint32 ArrayIndex)
		{
			const uint64 Key = GetKey(MipIndex, ArrayIndex);
			void*& Memory = LockedMips.FindOrAdd(Key);
			check(Memory == nullptr);
			return Memory;
		}

		inline void* Unlock(uint32 MipIndex, uint32 ArrayIndex)
		{
			uint64 Key = uint64(MipIndex) << 32 | ArrayIndex;
			return LockedMips.FindAndRemoveChecked(Key);
		}

	} LockedMipsTracker;
};

class FWebGPUVertexDeclaration : public FRHIVertexDeclaration
{
public:
	FWebGPUVertexDeclaration(const FVertexDeclarationElementList& Elements);
	~FWebGPUVertexDeclaration();

	// these two arrays are in sync
	TArray<TArray<wgpu::VertexAttribute>> LayoutAttributes;
	TArray<wgpu::VertexBufferLayout> Layouts;
};

struct FWebGPUShaderSetup
{
	wgpu::ShaderModule ShaderModule;
	int bIsCompiled = 0;

	FWebGPUShaderHeader Header;
	char* CompilingCode;

	TArray<wgpu::BindGroupLayoutEntry> BGLEntries;
	TArray<wgpu::BindGroupEntry> BGEntries;
	wgpu::BindGroupDescriptor BGDesc;
	wgpu::BindGroup BindGroup;

	TArray<uint8> GlobalParametersCache;

	// these are just for debugging
	FString OriginalSource;
	FString HlslSource;
	FShaderResourceTable BackupSRT;
};

/** This represents a vertex shader that hasn't been combined with a specific declaration to create a bound shader. */
template<typename BaseResourceType, int32 ShaderType, wgpu::ShaderStage Visibility>
class TWebGPUBaseShader : public BaseResourceType, public FWebGPUShaderSetup, public IRefCountedObject
{
public:
	enum { StaticFrequency = ShaderType };

	/** Initialization constructor. */
	TWebGPUBaseShader()=delete;
	TWebGPUBaseShader(TArrayView<const uint8> Code);

	/** Destructor */
	virtual ~TWebGPUBaseShader();

	// IRefCountedObject interface.
	virtual void AddRef() const override final
	{
		FRHIResource::AddRef();
	}
	virtual FReturnedRefCountValue Release() const override final
	{
		return FReturnedRefCountValue{FRHIResource::Release()};
	}
	virtual uint32 GetRefCount() const override final
	{
		return FRHIResource::GetRefCount();
	}
};

typedef TWebGPUBaseShader<FRHIVertexShader, SF_Vertex, wgpu::ShaderStage::Vertex> FWebGPUVertexShader;
typedef TWebGPUBaseShader<FRHIPixelShader, SF_Pixel, wgpu::ShaderStage::Fragment> FWebGPUPixelShader;
typedef TWebGPUBaseShader<FRHIComputeShader, SF_Compute, wgpu::ShaderStage::Compute> FWebGPUComputeShader;
// these aren't supported at all
typedef TWebGPUBaseShader<FRHIGeometryShader, SF_Geometry, wgpu::ShaderStage::None> FWebGPUGeometryShader;

class FWebGPUSamplerState : public FRHISamplerState
{
public:
	FWebGPUSamplerState(const FSamplerStateInitializerRHI& Initializer);
	~FWebGPUSamplerState();

	wgpu::Sampler State;
};

class FWebGPURasterizerState : public FRHIRasterizerState
{
public:
	FWebGPURasterizerState(const FRasterizerStateInitializerRHI& Initializer);
	~FWebGPURasterizerState();

	wgpu::PrimitiveState State;
};

class FWebGPUDepthStencilState : public FRHIDepthStencilState
{
public:
	FWebGPUDepthStencilState(const FDepthStencilStateInitializerRHI& Initializer);
	~FWebGPUDepthStencilState();

	wgpu::DepthStencilState State;
};

class FWebGPUShaderResourceView : public FRHIShaderResourceView
{
public:
	FWebGPUShaderResourceView(FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc);
	~FWebGPUShaderResourceView();

	wgpu::Buffer GetActiveBuffer();
	wgpu::TextureView GetActiveTexture();

	// Set by RHISetUniformBlockOffset, applied when the view is bound as a uniform block.
	uint32 UniformBlockDynamicOffset = 0;
};

class FWebGPUBlendState : public FRHIBlendState
{
public:
	FWebGPUBlendState(const FBlendStateInitializerRHI& Initializer);
	~FWebGPUBlendState();

	wgpu::BlendState State;
	wgpu::ColorWriteMask ColorMask;
};

class FWebGPURenderQuery : public FRHIRenderQuery
{
public:
	FWebGPURenderQuery(int Index, wgpu::Buffer ResultsBuffer);
	~FWebGPURenderQuery();
	
	int QueryIndex;
	wgpu::Buffer ResultsBuffer;
};

class FWebGPUGraphicsPipelineState : public FRHIGraphicsPipelineState
{
public:
	FWebGPUGraphicsPipelineState(const FGraphicsPipelineStateInitializer& InInitializer);
	~FWebGPUGraphicsPipelineState();
	
	
	FRHIGraphicsShader* GetShader(EShaderFrequency Frequency) const override
	{
		switch (Frequency)
		{
			case SF_Vertex: return VertexShader;
//			case SF_Mesh: return Initializer.BoundShaderState.GetMeshShader();
//			case SF_Amplification: return Initializer.BoundShaderState.GetAmplificationShader();
			case SF_Pixel: return PixelShader;
//			case SF_Geometry: return Initializer.BoundShaderState.GetGeometryShader();
			default: return nullptr;
		}
	}

	
	int* VertexShaderCompiled;
	int* FragmentShaderCompiled;

	wgpu::VertexState VertexState;
	wgpu::FragmentState FragmentState;
//	wgpu::RenderPipelineDescriptor PipelineDesc;

	TArray<wgpu::BindGroupLayout> BindGroupLayouts;


	TRefCountPtr<FWebGPUVertexDeclaration> VertexDecl;
	
	TRefCountPtr<FWebGPUVertexShader>     VertexShader;
	TRefCountPtr<FWebGPUPixelShader>      PixelShader;

	
	// Primitive type for vertex/index count lookups
	EPrimitiveType PrimitiveType;
	
	wgpu::DepthStencilState DepthStencilState;
	wgpu::PrimitiveState RasterizerState;
	wgpu::BlendState BlendState;
	wgpu::ColorWriteMask ColorMask;
	
	FGraphicsPipelineStateInitializer Initializer;
};

/** A null implementation of the dynamically bound RHI. */
class FWebGPURHI : public FDynamicRHI, public IRHICommandContext
{
public:

	FWebGPURHI();

	// FDynamicRHI interface.
	virtual void Init();
	virtual void Shutdown();
	virtual const TCHAR* GetName() override { return TEXT("WebGPURHI"); }
	virtual ERHIInterfaceType GetInterfaceType() const override { return ERHIInterfaceType::Null; }

	virtual FSamplerStateRHIRef RHICreateSamplerState(const FSamplerStateInitializerRHI& Initializer) final override;
	virtual FRasterizerStateRHIRef RHICreateRasterizerState(const FRasterizerStateInitializerRHI& Initializer) final override;
	virtual FDepthStencilStateRHIRef RHICreateDepthStencilState(const FDepthStencilStateInitializerRHI& Initializer) final override;
	virtual FBlendStateRHIRef RHICreateBlendState(const FBlendStateInitializerRHI& Initializer) final override;
	virtual FVertexDeclarationRHIRef RHICreateVertexDeclaration(const FVertexDeclarationElementList& Elements) final override;
	virtual FPixelShaderRHIRef RHICreatePixelShader(const FRHICreateShaderDesc& CreateShaderDesc) final override;
	virtual FVertexShaderRHIRef RHICreateVertexShader(const FRHICreateShaderDesc& CreateShaderDesc) final override;
	virtual FGeometryShaderRHIRef RHICreateGeometryShader(const FRHICreateShaderDesc& CreateShaderDesc) final override;
	virtual FComputeShaderRHIRef RHICreateComputeShader(const FRHICreateShaderDesc& CreateShaderDesc) final override;
	virtual FBoundShaderStateRHIRef RHICreateBoundShaderState(FRHIVertexDeclaration* VertexDeclaration, FRHIVertexShader* VertexShader, FRHIPixelShader* PixelShader, FRHIGeometryShader* GeometryShader) final override;
	virtual void RHIDispatchComputeShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ) final override;
	virtual void RHIDispatchIndirectComputeShader(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) final override;

	virtual FGPUFenceRHIRef RHICreateGPUFence(const FName& Name) final override { return FGPUFenceRHIRef(); }

#if ENABLE_LOW_LEVEL_MEM_TRACKER || UE_MEMORY_TRACE_ENABLED
	virtual void RHIUpdateAllocationTags(FRHICommandListBase& RHICmdList, FRHIBuffer* Buffer) final override 
	{
	}
#endif

	
	virtual void RHICreateTransition(FRHITransition* Transition, const FRHITransitionCreateInfo& CreateInfo) final override
	{
	}

	virtual void RHIReleaseTransition(FRHITransition* Transition) final override
	{
	}

	virtual void RHIBeginTransitions(TArrayView<const FRHITransition*> Transitions) final override
	{
	}

	virtual void RHIEndTransitions(TArrayView<const FRHITransition*> Transitions) final override
	{
	}

	virtual void RHISetMultipleViewports(uint32 Count, const FViewportBounds* Data) final override
	{

	}

	virtual FUniformBufferRHIRef RHICreateUniformBuffer(const void* Contents, const FRHIUniformBufferLayout* Layout, EUniformBufferUsage Usage, EUniformBufferValidation Validation) final override;
	virtual void RHIUpdateUniformBuffer(FRHICommandListBase& RHICmdList, FRHIUniformBuffer* UniformBufferRHI, const void* Contents) final override;
	virtual FRHIBufferInitializer RHICreateBufferInitializer(FRHICommandListBase& RHICmdList, const FRHIBufferCreateDesc& CreateDesc) final override;
	virtual FBufferRHIRef RHICreateBuffer(FRHICommandListBase& RHICmdList, FRHIBufferDesc const& Desc, ERHIAccess ResourceState, FRHIResourceCreateInfo& CreateInfo) final;
	virtual void* LockBuffer_BottomOfPipe(FRHICommandListBase& RHICmdList, FRHIBuffer* Buffer, uint32 Offset, uint32 SizeRHI, EResourceLockMode LockMode) final override;
	virtual void UnlockBuffer_BottomOfPipe(FRHICommandListBase& RHICmdList, FRHIBuffer* Buffer) final override;

	virtual void RHIReplaceResources(FRHICommandListBase& RHICmdList, TArray<FRHIResourceReplaceInfo>&& ReplaceInfos) final override
	{

	}

	virtual void RHIClearUAVFloat(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FVector4f& Values) final override
	{

	}

	virtual void RHIClearUAVUint(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FUintVector4& Values) final override
	{

	}

	virtual FRHICalcTextureSizeResult RHICalcTexturePlatformSize(FRHITextureDesc const& Desc, uint32 FirstMipIndex) override final
	{
		return {};
	}

	virtual void RHIGetTextureMemoryStats(FTextureMemoryStats& OutStats) final override
	{

	}

	virtual bool RHIGetTextureMemoryVisualizeData(FColor* TextureData,int32 SizeX,int32 SizeY,int32 Pitch,int32 PixelSize) final override
	{ 
		return false; 
	}



	virtual FShaderResourceViewRHIRef RHICreateShaderResourceView(class FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc);

	virtual FUnorderedAccessViewRHIRef RHICreateUnorderedAccessView(class FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
	{
		return new FRHIUnorderedAccessView(Resource, ViewDesc);
	}

	virtual uint32 RHIComputeMemorySize(FRHITexture* TextureRHI) final override
	{ 
		return 0; 
	}

	virtual FRHITextureInitializer RHICreateTextureInitializer(FRHICommandListBase& RHICmdList, const FRHITextureCreateDesc& CreateDesc) final override;

	virtual FTextureRHIRef RHIAsyncCreateTexture2D(uint32 SizeX, uint32 SizeY, uint8 Format, uint32 NumMips, ETextureCreateFlags Flags, ERHIAccess InResourceState, void** InitialMipData, uint32 NumInitialMips, const TCHAR* DebugName, FGraphEventRef& OutCompletionEvent) final override;

	virtual FRHILockTextureResult RHILockTexture(FRHICommandListImmediate& RHICmdList, const FRHILockTextureArgs& Arguments) final override;
	virtual void                  RHIUnlockTexture(FRHICommandListImmediate& RHICmdList, const FRHILockTextureArgs& Arguments) final override;

	virtual void RHIUpdateTexture2D(FRHICommandListBase&, FRHITexture* Texture, uint32 MipIndex, const struct FUpdateTextureRegion2D& UpdateRegion, uint32 SourcePitch, const uint8* SourceData);
	virtual void RHIUpdateTexture3D(FRHICommandListBase&, FRHITexture* Texture, uint32 MipIndex, const struct FUpdateTextureRegion3D& UpdateRegion, uint32 SourceRowPitch, uint32 SourceDepthPitch, const uint8* SourceData);
	virtual void RHICopyTexture(FRHITexture* SourceTexture, FRHITexture* DestTexture, const FRHICopyTextureInfo& CopyInfo);

	virtual void RHICopyBufferRegion(FRHIBuffer* DestBuffer, uint64 DstOffset, FRHIBuffer* SourceBuffer, uint64 SrcOffset, uint64 NumBytes) final override
	{
	}

	virtual void RHIBindDebugLabelName(FRHICommandListBase& RHICmdList, FRHITexture* Texture, const TCHAR* Name) final override
	{

	}

	virtual void RHIReadSurfaceData(FRHITexture* Texture,FIntRect Rect,TArray<FColor>& OutData,FReadSurfaceDataFlags InFlags) final override
	{ 
		OutData.AddZeroed(Rect.Width() * Rect.Height()); 
	}


	virtual void RHIMapStagingSurface(FRHITexture* Texture, FRHIGPUFence* Fence, void*& OutData, int32& OutWidth, int32& OutHeight, uint32 GPUIndex) final override
	{

	}


	virtual void RHIUnmapStagingSurface(FRHITexture* Texture, uint32 GPUIndex) final override
	{

	}

	virtual void RHIReadSurfaceFloatData(FRHITexture* Texture,FIntRect Rect,TArray<FFloat16Color>& OutData,ECubeFace CubeFace,int32 ArrayIndex,int32 MipIndex) final override
	{

	}

	virtual void RHIRead3DSurfaceFloatData(FRHITexture* Texture,FIntRect Rect,FIntPoint ZMinMax,TArray<FFloat16Color>& OutData) final override
	{

	}



	virtual FRenderQueryRHIRef RHICreateRenderQuery(ERenderQueryType QueryType) final override;
	virtual void RHIBeginRenderQuery(FRHIRenderQuery* RenderQuery) final override;
	virtual void RHIEndRenderQuery(FRHIRenderQuery* RenderQuery) final override;
	virtual bool RHIGetRenderQueryResult(FRHIRenderQuery* RenderQuery, uint64& OutResult, bool bWait, uint32 GPUIndex = INDEX_NONE) final override;

	virtual void RHIEndDrawingViewport(FRHICommandListImmediate& RHICmdList, FRHIViewport* ViewportRHI, const FRHIPresentArgsWithStats& PresentArgs) final override;
	virtual FTextureRHIRef RHIGetViewportBackBuffer(FRHIViewport* Viewport) final override;

	virtual void RHIEndFrame(const FRHIEndFrameArgs& Args) final override;

	virtual void RHIAliasTextureResources(FTextureRHIRef& DestTexture, FTextureRHIRef& SrcTexture) final override
	{

	}

	virtual FViewportRHIRef RHICreateViewport(const FRHIViewportCreateDesc& CreateDesc) final override;
	virtual void RHIReconfigureViewport(FRHIViewport* Viewport, const FRHIViewportDesc& NewDesc) final override;

	virtual void RHITick(float DeltaTime) final override
	{

	}

	virtual void RHISetStreamSource(uint32 StreamIndex, FRHIBuffer* VertexBuffer, uint32 Offset) final override;

	virtual void RHISetViewport(float MinX, float MinY, float MinZ, float MaxX, float MaxY, float MaxZ) final override;
	virtual void RHISetScissorRect(bool bEnable, uint32 MinX, uint32 MinY, uint32 MaxX, uint32 MaxY) final override;

	virtual void RHISetStaticUniformBuffers(const FUniformBufferStaticBindings& InUniformBuffers) final override;
	virtual void RHISetStaticUniformBuffer(FUniformBufferStaticSlot Slot, FRHIUniformBuffer* Buffer) final override;
	virtual void RHISetUniformBlockOffset(FRHIShaderResourceView* SRV, uint32 Offset) final override;
	virtual void RHISetShaderParameters(FRHIGraphicsShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters) final override;
	virtual void RHISetShaderParameters(FRHIComputeShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters) final override;

	virtual void RHIBeginRenderPass(const FRHIRenderPassInfo& InInfo, const TCHAR* InName) final override;
	virtual void RHIEndRenderPass() final override;

	virtual void RHIDrawPrimitive(uint32 BaseVertexIndex, uint32 NumPrimitives, uint32 NumInstances) final override;
	virtual void RHIDrawPrimitiveIndirect(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) final override;
	virtual void RHIDrawIndexedPrimitive(FRHIBuffer* IndexBuffer, int32 BaseVertexIndex, uint32 FirstInstance, uint32 NumVertices, uint32 StartIndex, uint32 NumPrimitives, uint32 NumInstances) final override;
	virtual void RHIDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBuffer, FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) final override;
	virtual void RHIMultiDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBuffer, FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset, FRHIBuffer* CountBuffer, uint32 CountBufferOffset, uint32 MaxDrawArguments) final override;

	virtual void RHICopyToStagingBuffer(FRHIBuffer* SourceBufferRHI, FRHIStagingBuffer* DestinationStagingBufferRHI, uint32 InOffset, uint32 InNumBytes)
	{

	}

	virtual void RHIWriteGPUFence(FRHIGPUFence* FenceRHI)
	{

	}

	virtual void RHIBlockUntilGPUIdle() final override
	{
	}
	virtual bool RHIGetAvailableResolutions(FScreenResolutionArray& Resolutions, bool bIgnoreRefreshRate) final override
	{ 
		return false; 
	}
	virtual void RHIGetSupportedResolution(uint32& Width, uint32& Height) final override
	{

	}
	virtual void RHISetDepthBounds(float MinDepth, float MaxDepth) final override
	{
	}
	virtual void RHISetShadingRate(EVRSShadingRate ShadingRate, EVRSRateCombiner Combiner) final override
	{
	}
	virtual void* RHIGetNativeDevice() final override
	{ 
		return 0; 
	}

#if WITH_RHI_BREADCRUMBS
	virtual void RHIBeginBreadcrumbGPU(FRHIBreadcrumbNode* Breadcrumb) final override
	{
	}
	virtual void RHIEndBreadcrumbGPU(FRHIBreadcrumbNode* Breadcrumb) final override
	{
	}
#endif

	virtual class IRHICommandContext* RHIGetDefaultContext() final override
	{ 
		return this; 
	}

	virtual IRHIComputeContext* RHIGetCommandContext(ERHIPipeline InPipeline) final override
	{
		return this;
	}

	virtual FRHIFinalizeContextsResult RHIFinalizeContexts(FRHIFinalizeContextsArgs&& Args) final override
	{
		return {};
	}

	virtual void RHISubmitCommandLists(FRHISubmitCommandListsArgs&& Args) final override
	{
	}

	virtual FGraphicsPipelineStateRHIRef RHICreateGraphicsPipelineState(const FGraphicsPipelineStateInitializer& Initializer) final override;
	virtual FComputePipelineStateRHIRef RHICreateComputePipelineState(const FComputePipelineStateInitializer& Initializer) final override;

	virtual void RHISetGraphicsPipelineState(FRHIGraphicsPipelineState* GraphicsState, uint32 StencilRef, bool bApplyAdditionalState) final override;
	virtual void RHISetComputePipelineState(FRHIComputePipelineState* ComputeState) final override;

private:
	FLargeMemoryData MemoryBuffer;

	/** Allocates a static buffer for RHI functions to return as a write destination. */
	void* GetStaticBuffer(size_t Size);
	void* GetStaticTextureBuffer(int32 SizeX, int32 SizeY, EPixelFormat Format, uint32& DestStride, uint64* OutLockedByteCount = nullptr);

	TRefCountPtr<FWebGPUGraphicsPipelineState> CurrentPSO;
	TRefCountPtr<FRHIComputePipelineState> CurrentComputeState;
	
	FRHIRenderPassInfo CurrentRPInfo;

	TArray<FRHIUniformBuffer*> StaticUniformBuffers;

	wgpu::CommandEncoder Encoder;
	wgpu::RenderPassEncoder Pass;
	
	wgpu::QuerySet CurrentQuerySet = nullptr;
	int NextQueryIndex = 0;
	wgpu::Buffer QueryResolveBuffer = nullptr;
	wgpu::Buffer QueryResultsBuffer = nullptr;

	FWebGPUBuffer* BoundVertexBuffers[16];


	bool CommitGraphicsResourceTables();
	bool PreDraw();

	template <class ShaderType>
	bool SetResourcesFromTables(ShaderType* Shader, EShaderFrequency Frequency);

};



template<>
struct TWebGPUResourceTraits<FRHIVertexDeclaration>
{
	typedef FWebGPUVertexDeclaration TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIVertexShader>
{
	typedef FWebGPUVertexShader TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIGeometryShader>
{
	typedef FWebGPUGeometryShader TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIPixelShader>
{
	typedef FWebGPUPixelShader TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIComputeShader>
{
	typedef FWebGPUComputeShader TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIRenderQuery>
{
	typedef FWebGPURenderQuery TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIUniformBuffer>
{
	typedef FWebGPUUniformBuffer TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIBuffer>
{
	typedef FWebGPUBuffer TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIShaderResourceView>
{
	typedef FWebGPUShaderResourceView TConcreteType;
};
//template<>
//struct TWebGPUResourceTraits<FRHIUnorderedAccessView>
//{
//	typedef FWebGPUUnorderedAccessView TConcreteType;
//};
//
template<>
struct TWebGPUResourceTraits<FRHISamplerState>
{
	typedef FWebGPUSamplerState TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIRasterizerState>
{
	typedef FWebGPURasterizerState TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIDepthStencilState>
{
	typedef FWebGPUDepthStencilState TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIBlendState>
{
	typedef FWebGPUBlendState TConcreteType;
};
//template<>
//struct TWebGPUResourceTraits<FRHIGPUFence>
//{
//	typedef FWebGPUGPUFence TConcreteType;
//};

template<>
struct TWebGPUResourceTraits<FRHITexture>
{
	typedef FWebGPUTexture TConcreteType;
};

template<>
struct TWebGPUResourceTraits<FRHIViewport>
{
	typedef FWebGPUViewport TConcreteType;
};
template<>
struct TWebGPUResourceTraits<FRHIGraphicsPipelineState>
{
	typedef FWebGPUGraphicsPipelineState TConcreteType;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
