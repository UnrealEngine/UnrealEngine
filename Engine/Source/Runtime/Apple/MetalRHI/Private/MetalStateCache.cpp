// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalStateCache.cpp: Metal RHI state cache implementation.
=============================================================================*/

#include "MetalStateCache.h"

#include "MetalRHIPrivate.h"
#include "MetalRHIRenderQuery.h"
#include "MetalShaderTypes.h"
#include "MetalGraphicsPipelineState.h"
#include "MetalProfiler.h"
#include "MetalCommandBuffer.h"
#include "Metal3CommandEncoder.h"
#include "Metal4CommandEncoder.h"
#include "MetalVertexDeclaration.h"
#include "MetalBindlessDescriptors.h"
#include "RHIShaderParametersShared.h"
#include "MetalResourceCollection.h"
#include "MetalDescriptorRange.h"
#include "MetalDynamicRHI.h"
#include "MetalStaticSamplers.h"
#include "RHIUniformBufferUtilities.h"

#if PLATFORM_MAC
	#ifndef UINT128_MAX
		#define UINT128_MAX (((__uint128_t)1 << 127) - (__uint128_t)1 + ((__uint128_t)1 << 127))
	#endif
	#define FMETALTEXTUREMASK_MAX UINT128_MAX
#else
	#define FMETALTEXTUREMASK_MAX UINT32_MAX
#endif

static MTL::TriangleFillMode TranslateFillMode(ERasterizerFillMode FillMode)
{
	switch (FillMode)
	{
		case FM_Wireframe:	return MTL::TriangleFillModeLines;
		case FM_Point:		return MTL::TriangleFillModeFill;
		default:			return MTL::TriangleFillModeFill;
	};
}

static MTL::CullMode TranslateCullMode(ERasterizerCullMode CullMode)
{
	switch (CullMode)
	{
		case CM_CCW:	return MTL::CullModeFront;
		case CM_CW:		return MTL::CullModeBack;
		default:		return MTL::CullModeNone;
	}
}

static MTL::DepthClipMode TranslateDepthClipMode(ERasterizerDepthClipMode DepthClipMode)
{
	switch (DepthClipMode)
	{
	case ERasterizerDepthClipMode::DepthClip:	return MTL::DepthClipModeClip;
	case ERasterizerDepthClipMode::DepthClamp:	return MTL::DepthClipModeClamp;
	default:									return MTL::DepthClipModeClip;
	}
}

static bool IsMSAAResolvableFormat(FMetalDevice& Device, MTL::PixelFormat Format)
{
	static const bool bApple4 = Device.GetDevice()->supportsFamily(MTL::GPUFamilyApple4);
	static const bool bApple9 = Device.GetDevice()->supportsFamily(MTL::GPUFamilyApple9);
	switch (Format)
	{
		case MTL::PixelFormatR32Float:
		case MTL::PixelFormatRG32Float:
		case MTL::PixelFormatRGBA32Float:
			return bApple9;
		case MTL::PixelFormatR16Snorm:
		case MTL::PixelFormatRG16Snorm:
		case MTL::PixelFormatRGBA16Snorm:
			return bApple4;
		case MTL::PixelFormatR8Uint:
		case MTL::PixelFormatR8Sint:
		case MTL::PixelFormatR16Uint:
		case MTL::PixelFormatR16Sint:
		case MTL::PixelFormatR32Uint:
		case MTL::PixelFormatR32Sint:
		case MTL::PixelFormatRG8Uint:
		case MTL::PixelFormatRG8Sint:
		case MTL::PixelFormatRG16Uint:
		case MTL::PixelFormatRG16Sint:
		case MTL::PixelFormatRG32Uint:
		case MTL::PixelFormatRG32Sint:
		case MTL::PixelFormatRGBA8Uint:
		case MTL::PixelFormatRGBA8Sint:
		case MTL::PixelFormatRGB10A2Uint:
		case MTL::PixelFormatRGBA16Uint:
		case MTL::PixelFormatRGBA16Sint:
		case MTL::PixelFormatRGBA32Uint:
		case MTL::PixelFormatRGBA32Sint:
			return false;
		default:
			return true;
	}
}

// A bound resolve texture needs a resolving store action, and a resolving store action needs a resolve texture.
// EMultisampleResolve keeps the MSAA contents (like Vulkan's Store + resolve) unless the attachment is memoryless.
// Without a usable resolve texture the contents are still kept so a shader resolve can read them.
static MTL::StoreAction GetMetalRTStoreAction(ERenderTargetStoreAction StoreAction, bool bHasResolveTexture, bool bMemoryless)
{
	switch (StoreAction)
	{
		case ERenderTargetStoreAction::EStore:
			return bHasResolveTexture ? MTL::StoreActionStoreAndMultisampleResolve : MTL::StoreActionStore;
		case ERenderTargetStoreAction::EMultisampleResolve:
			if (bMemoryless)
			{
				return bHasResolveTexture ? MTL::StoreActionMultisampleResolve : MTL::StoreActionDontCare;
			}
			return bHasResolveTexture ? MTL::StoreActionStoreAndMultisampleResolve : MTL::StoreActionStore;
		default:
			return MTL::StoreActionDontCare;
	}
}

template<typename RenderPassDescType>
void TMetalRenderPassDescriptorPool<RenderPassDescType>::ReleaseDescriptor(FMetalDevice& Device, RenderPassDescType* Desc)
{
	// Both MTL and MTL4 RenderPassDescriptor use the same MTL:: attachment types
	MTL::RenderPassColorAttachmentDescriptorArray* Attachments = Desc->colorAttachments();
	for (uint32 i = 0; i < MaxSimultaneousRenderTargets; i++)
	{
		MTL::RenderPassColorAttachmentDescriptor* Color = Attachments->object(i);
		Color->setTexture(nullptr);
		Color->setResolveTexture(nullptr);
		Color->setResolveLevel(0);
		Color->setResolveSlice(0);
		Color->setResolveDepthPlane(0);
		Color->setStoreAction(MTL::StoreActionStore);
	}

	MTL::RenderPassDepthAttachmentDescriptor* Depth = Desc->depthAttachment();
	Depth->setTexture(nullptr);
	Depth->setResolveTexture(nullptr);
	Depth->setResolveLevel(0);
	Depth->setResolveSlice(0);
	Depth->setDepthResolveFilter(MTL::MultisampleDepthResolveFilterSample0);
	Depth->setStoreAction(MTL::StoreActionStore);

	MTL::RenderPassStencilAttachmentDescriptor* Stencil = Desc->stencilAttachment();
	Stencil->setTexture(nullptr);
	Stencil->setResolveTexture(nullptr);
	Stencil->setResolveLevel(0);
	Stencil->setResolveSlice(0);
	Stencil->setStencilResolveFilter(MTL::MultisampleStencilResolveFilterSample0);
	Stencil->setStoreAction(MTL::StoreActionStore);

	Desc->setVisibilityResultBuffer(nullptr);

	if (Device.SupportsFeature(EMetalFeaturesLayeredRendering))
	{
		Desc->setRenderTargetArrayLength(1);
	}

	Cache.Push(Desc);
}

template class TMetalRenderPassDescriptorPool<MTL::RenderPassDescriptor>;
template class TMetalRenderPassDescriptorPool<MTL4::RenderPassDescriptor>;

FMetalStateCache::FMetalStateCache(FMetalDevice& MetalDevice)
: Device(MetalDevice)
, bIsMetal4Device(MetalDevice.IsMetal4Device())
, DepthStore(MTL::StoreActionUnknown)
, StencilStore(MTL::StoreActionUnknown)
, VisibilityResults(nullptr)
, VisibilityMode(MTL::VisibilityResultModeDisabled)
, VisibilityOffset(0)
, DepthStencilState(nullptr)
, RasterizerState(nullptr)
, StencilRef(0)
, BlendFactor(FLinearColor::Transparent)
, FrameBufferSize(CGSizeMake(0.0, 0.0))
, RenderTargetArraySize(1)
, RasterBits(0)
, PipelineBits(0)
, bIsRenderTargetActive(false)
, bHasValidRenderTarget(false)
, bHasValidColorTarget(false)
{
	FMemory::Memzero(Viewport);
	FMemory::Memzero(Scissor);
	
	ActiveViewports = 0;
	ActiveScissors = 0;
	
	for (uint32 i = 0; i < MaxSimultaneousRenderTargets; i++)
	{
		ColorStore[i] = MTL::StoreActionUnknown;
	}
	
	FMemory::Memzero(RenderPassInfo);
	FMemory::Memzero(DirtyUniformBuffers);
	
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	// Reset Vertex Buffer Offsets.
	for (uint32 i = 0; i < UE_ARRAY_COUNT(VertexBufferVAs); i++)
	{
		VertexBufferVAs[i].addr = 0;
		VertexBufferVAs[i].stride = 0;
		VertexBufferVAs[i].length = 0;
	}
	
	// Clear CBV table
	for (uint32 Frequency = 0; Frequency < EMetalShaderStages::Num; Frequency++)
	{
		for (uint32 i = 0; i < TopLevelABNumEntry; i++)
		{
			CBVTable[Frequency][i] = 0ull;
		}
	}
#endif
}

FMetalStateCache::~FMetalStateCache()
{
	RenderPassDesc.Reset();

	InternalResetStageBindings();
	
	VisibilityResults = nullptr;
}

void FMetalStateCache::InternalResetStageBindings()
{
	for (uint32 i = 0; i < MaxVertexElementCount; i++)
	{
		VertexBuffers[i].Buffer = nullptr;
		VertexBuffers[i].Bytes = nullptr;
#if METAL_RHI_RAYTRACING
		VertexBuffers[i].AccelerationStructure = nullptr;
#endif
		VertexBuffers[i].Length = 0;
		VertexBuffers[i].Offset = 0;
	}
	
	for (uint32 Frequency = 0; Frequency < EMetalShaderStages::Num; Frequency++)
	{
		FMetalBufferBindings& StageBufferBindings = ShaderBuffers[Frequency];
		FMetalSamplerBindings& StageSamplerBindings = ShaderSamplers[Frequency];
		FMetalTextureBindings& StageTextureBindings = ShaderTextures[Frequency];
		
		StageBufferBindings.Bound = 0;
		
		for (uint32 i = 0; i < ML_MaxSamplers; i++)
		{
			StageSamplerBindings.Samplers[i] = nullptr;
		}
		for (uint32 i = 0; i < ML_MaxBuffers; i++)
		{
			FMetalBufferBinding& CurrentBufferBinding = StageBufferBindings.Buffers[i];
			
			CurrentBufferBinding.Buffer = nullptr;
#if METAL_RHI_RAYTRACING
			CurrentBufferBinding.AccelerationStructure = nullptr;
#endif
			CurrentBufferBinding.Bytes = nullptr;
			CurrentBufferBinding.Length = 0;
			CurrentBufferBinding.ElementRowPitch = 0;
			CurrentBufferBinding.Offset = 0;
			CurrentBufferBinding.Usage = MTL::ResourceUsage(0);
			StageBufferBindings.Formats[i] = PF_Unknown;
		}
		ShaderBuffers[Frequency].Bound = 0;
		
		for (uint32 i = 0; i < ML_MaxTextures; i++)
		{
			StageTextureBindings.Textures[i] = nullptr;
			StageTextureBindings.Usage[i] = MTL::ResourceUsage(0);
		}
		StageTextureBindings.Bound = 0;
	}
}

void FMetalStateCache::Reset()
{
	SampleCount = 0;
	
	FMemory::Memzero(Viewport);
	FMemory::Memzero(Scissor);
	
	ActiveViewports = 0;
	ActiveScissors = 0;
	
	FMemory::Memzero(RenderPassInfo);
	bIsRenderTargetActive = false;
	bHasValidRenderTarget = false;
	bHasValidColorTarget = false;
	
	VisibilityResults = nullptr;
	VisibilityMode = MTL::VisibilityResultModeDisabled;
	VisibilityOffset = 0;
	
	DepthStencilState.SafeRelease();
	RasterizerState.SafeRelease();
	GraphicsPSO.SafeRelease();
	ComputeShader.SafeRelease();
	PreviousComputeShader.SafeRelease();
	PreviousComputePipeline.Reset();
	// Idle pooled contexts must not retain their last render targets.
	for (int32 Index = 0; Index < MaxSimultaneousRenderTargets; ++Index)
	{
		ColorTargets[Index].SafeRelease();
		ResolveTargets[Index].SafeRelease();
	}
	DepthStencilSurface.SafeRelease();
	DepthStencilResolve.SafeRelease();
	StencilRef = 0;
	
	if(RenderPassDesc.IsValid())
	{
		GetUnifiedRenderPassDescriptorPool().ReleaseDescriptor(Device, RenderPassDesc);
	}

	RenderPassDesc.Reset();
	
	for (uint32 i = 0; i < MaxSimultaneousRenderTargets; i++)
	{
		ColorStore[i] = MTL::StoreActionUnknown;
	}
	DepthStore = MTL::StoreActionUnknown;
	StencilStore = MTL::StoreActionUnknown;
	
	BlendFactor = FLinearColor::Transparent;
	FrameBufferSize = CGSizeMake(0.0, 0.0);
	RenderTargetArraySize = 0;
	
	RasterBits = EMetalRenderFlagMask;
	PipelineBits = EMetalPipelineFlagMask;
	
	FMemory::Memzero(DirtyUniformBuffers);
	FMemory::Memzero(BoundUniformBuffers);
	ActiveUniformBuffers.Reset();
	
	InternalResetStageBindings();
	
	SetRenderTargetsActive(false);
	
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if(GIsMetalInitialized)
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		
		if(BindlessDescriptorManager->IsSupported())
		{
			for (uint32 i = 0; i < UE_ARRAY_COUNT(VertexBufferVAs); i++)
			{
				VertexBufferVAs[i].addr = 0;
				VertexBufferVAs[i].stride = 0;
				VertexBufferVAs[i].length = 0;
			}
			
			// Clear CBV table
			for (uint32 Frequency = 0; Frequency < EMetalShaderStages::Num; Frequency++)
			{
				for (uint32 i = 0; i < TopLevelABNumEntry; i++)
				{
					CBVTable[Frequency][i] = 0ull;
				}
			}
		}
	}
#endif
	
	ResetBindings();
}

void FMetalStateCache::ResetBindings()
{
	if(GIsMetalInitialized)
	{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		
		if(BindlessDescriptorManager->IsSupported())
		{
			DirtyUniformBuffers[EMetalShaderStages::Vertex] = 0xffffffff;
			DirtyUniformBuffers[EMetalShaderStages::Pixel] = 0xffffffff;
	#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
			DirtyUniformBuffers[EMetalShaderStages::Geometry] = 0xffffffff;
	#endif
	#if PLATFORM_SUPPORTS_MESH_SHADERS
			DirtyUniformBuffers[EMetalShaderStages::Mesh] = 0xffffffff;
			DirtyUniformBuffers[EMetalShaderStages::Amplification] = 0xffffffff;
	#endif
		}
#endif
	}
	SetRenderTargetsActive(false);
}

static bool MTLScissorRectEqual(MTL::ScissorRect const& Left, MTL::ScissorRect const& Right)
{
	return Left.x == Right.x && Left.y == Right.y && Left.width == Right.width && Left.height == Right.height;
}

void FMetalStateCache::SetScissorRect(bool const bEnable, MTL::ScissorRect const& Rect)
{
	if (bEnable)
	{
		Scissor[0] = Rect;
	}
	else
	{
		Scissor[0].x = Viewport[0].originX;
		Scissor[0].y = Viewport[0].originY;
		Scissor[0].width = Viewport[0].width;
		Scissor[0].height = Viewport[0].height;
	}
	
	// FrameBufferSize will be 0 if using RT-less rasterization, so ignore
	if(FrameBufferSize.width != 0 && FrameBufferSize.height != 0)
	{
		Scissor[0].width = FMath::Max((Scissor[0].x + Scissor[0].width <= FMath::RoundToInt32(FrameBufferSize.width)) ? Scissor[0].width : FMath::RoundToInt32(FrameBufferSize.width) - Scissor[0].x, (NS::UInteger)0u);
		Scissor[0].height = FMath::Max((Scissor[0].y + Scissor[0].height <= FMath::RoundToInt32(FrameBufferSize.height)) ? Scissor[0].height : FMath::RoundToInt32(FrameBufferSize.height) - Scissor[0].y, (NS::UInteger)0u);
	}

	RasterBits |= EMetalRenderFlagScissorRect;
	
	ActiveScissors = 1;
}

void FMetalStateCache::SetBlendFactor(FLinearColor const& InBlendFactor)
{
	if(BlendFactor != InBlendFactor)
	{
		BlendFactor = InBlendFactor;
		RasterBits |= EMetalRenderFlagBlendColor;
	}
}

void FMetalStateCache::SetStencilRef(uint32 const InStencilRef)
{
	if(StencilRef != InStencilRef)
	{
		StencilRef = InStencilRef;
		RasterBits |= EMetalRenderFlagStencilReferenceValue;
	}
}

void FMetalStateCache::SetDepthStencilState(FMetalDepthStencilState* InDepthStencilState)
{
	if(DepthStencilState != InDepthStencilState)
	{
		DepthStencilState = InDepthStencilState;
		RasterBits |= EMetalRenderFlagDepthStencilState;
	}
}

void FMetalStateCache::SetRasterizerState(FMetalRasterizerState* InRasterizerState)
{
	if(RasterizerState != InRasterizerState)
	{
		RasterizerState = InRasterizerState;
#if PLATFORM_VISIONOS
		RasterBits |= EMetalRenderFlagFrontFacingWinding|EMetalRenderFlagCullMode|EMetalRenderFlagDepthBias|EMetalRenderFlagTriangleFillMode;
#else
		RasterBits |= EMetalRenderFlagFrontFacingWinding|EMetalRenderFlagCullMode|EMetalRenderFlagDepthBias|EMetalRenderFlagTriangleFillMode|EMetalRenderFlagDepthClipMode;
#endif
	}
}

void FMetalStateCache::SetComputeShader(FMetalComputeShader* InComputeShader, const FSpecializationContainerType& InSpecConstants)
{
	if(ComputeShader != InComputeShader || ComputeSpecConstants != InSpecConstants)
	{
		ComputeShader = InComputeShader;
		ComputeSpecConstants = InSpecConstants;
		// PreviousComputeShader alone can't distinguish "same shader, different spec constants",
		// so null it out to guarantee SetComputePipelineState rebinds the correct specialized pipeline.
		PreviousComputeShader = nullptr;
		PreviousComputePipeline.Reset();

		PipelineBits |= EMetalPipelineFlagComputeShader;
		
		DirtyUniformBuffers[EMetalShaderStages::Compute] = 0xffffffff;

		ShaderTextures[EMetalShaderStages::Compute].ResetBound();

		for (const auto& PackedGlobalArray : InComputeShader->Bindings.PackedGlobalArrays)
		{
			ShaderParameters[EMetalShaderStages::Compute].PrepareGlobalUniforms(CrossCompiler::PackedTypeNameToTypeIndex(PackedGlobalArray.TypeName), PackedGlobalArray.Size);
		}
	}
}

static const TCHAR* GetColorAttachmentName(uint32 Index)
{
	static_assert(MaxSimultaneousRenderTargets == 8, "Update the attachment names");
	static const TCHAR* Names[MaxSimultaneousRenderTargets] = { TEXT("Color 0"), TEXT("Color 1"), TEXT("Color 2"), TEXT("Color 3"), TEXT("Color 4"), TEXT("Color 5"), TEXT("Color 6"), TEXT("Color 7") };
	return Names[Index];
}

static bool IsLayeredRenderTarget(const FRHITextureDesc& Desc)
{
	return Desc.IsTextureArray() || Desc.IsTexture3D() || Desc.IsTextureCube();
}

FMetalStateCache::FAttachmentActions FMetalStateCache::ResolveAttachmentActions(const FMetalSurface& Target, const FMetalSurface* ResolveTarget, ERenderTargetLoadAction LoadAction, ERenderTargetStoreAction StoreAction, bool bSingleSampleStoreIfUsed, const TCHAR* AttachmentName) const
{
	FAttachmentActions Actions;
	MTL::Texture* Texture = Target.Texture.get();
	const bool bMultisampled = Texture->sampleCount() > 1;

	MTL::Texture* ResolveTexture = nullptr;
	if (bMultisampled && ResolveTarget && ResolveTarget != &Target && IsMSAAResolvableFormat(Device, Texture->pixelFormat()))
	{
		ResolveTexture = ResolveTarget->Texture.get();
		if (!ResolveTexture && StoreAction == ERenderTargetStoreAction::EMultisampleResolve)
		{
			// Back-buffer resolve target without a drawable this frame: keep the MSAA contents.
			StoreAction = ERenderTargetStoreAction::EStore;
		}
	}
	if (!bMultisampled && (StoreAction == ERenderTargetStoreAction::EMultisampleResolve || (bSingleSampleStoreIfUsed && StoreAction == ERenderTargetStoreAction::ENoAction)))
	{
		// Covers -nomsaa resolves and the store-if-used rule that single-sample depth and stencil keep from StartRenderPass.
		StoreAction = ERenderTargetStoreAction::EStore;
	}
	if (StoreAction == ERenderTargetStoreAction::ENoAction)
	{
		ResolveTexture = nullptr;
	}
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	ensureMsgf(ResolveTexture || StoreAction != ERenderTargetStoreAction::EMultisampleResolve, TEXT("%s: MSAA resolve requested without a usable resolve target"), AttachmentName);
#endif

#if PLATFORM_IOS
	if (Texture->storageMode() == MTL::StorageModeMemoryless)
	{
		Actions.bMemoryless = true;
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		ensureMsgf(!bMultisampled || LoadAction != ERenderTargetLoadAction::ELoad, TEXT("%s: memoryless MSAA attachment cannot be loaded"), AttachmentName);
#endif
		LoadAction = ERenderTargetLoadAction::EClear;
		StoreAction = ResolveTexture ? ERenderTargetStoreAction::EMultisampleResolve : ERenderTargetStoreAction::ENoAction;
	}
#endif

	Actions.Load = GetMetalRTLoadAction(LoadAction);
	Actions.Store = GetMetalRTStoreAction(StoreAction, ResolveTexture != nullptr, Actions.bMemoryless);
	Actions.ResolveTexture = ResolveTexture;
	return Actions;
}

void FMetalStateCache::ApplyAttachmentActions(MTL::RenderPassAttachmentDescriptor* Attachment, MTL::Texture* Texture, const FAttachmentActions& Actions, uint32 Level, uint32 Slice, bool bIsTexture3D)
{
	Attachment->setTexture(Texture);
	Attachment->setLevel(Level);
	Attachment->setSlice(bIsTexture3D ? 0 : Slice);
	Attachment->setDepthPlane(bIsTexture3D ? Slice : 0);
	Attachment->setLoadAction(Actions.Load);
	// Memoryless attachments cannot defer their store action to the end of encoding.
	Attachment->setStoreAction(Actions.bMemoryless ? Actions.Store : MTL::StoreActionUnknown);
	if (Actions.ResolveTexture)
	{
		Attachment->setResolveTexture(Actions.ResolveTexture);
		Attachment->setResolveLevel(Level);
		Attachment->setResolveSlice(bIsTexture3D ? 0 : Slice);
		Attachment->setResolveDepthPlane(bIsTexture3D ? Slice : 0);
	}
}

void FMetalStateCache::AccumulateFrameBufferSize(FRenderPassSetup& Setup, uint32 Width, uint32 Height)
{
	if (!Setup.bFrameBufferSizeSet)
	{
		Setup.bFrameBufferSizeSet = true;
		FrameBufferSize = CGSizeMake(Width, Height);
	}
	else
	{
		FrameBufferSize.width = FMath::Min(FrameBufferSize.width, (CGFloat)Width);
		FrameBufferSize.height = FMath::Min(FrameBufferSize.height, (CGFloat)Height);
	}
}

bool FMetalStateCache::SetupColorAttachment(FRenderPassSetup& Setup, uint32 Index, const FRHIRenderPassInfo::FColorEntry& Entry)
{
	ColorTargets[Index] = Entry.RenderTarget;
	ResolveTargets[Index] = Entry.ResolveTarget;

	FMetalSurface& Surface = *GetMetalSurfaceFromRHITexture(Entry.RenderTarget);
	FMetalSurface* ResolveSurface = GetMetalSurfaceFromRHITexture(Entry.ResolveTarget);

	AccumulateFrameBufferSize(Setup, FMath::Max((uint32)(Surface.GetDesc().Extent.X >> Entry.MipIndex), 1u), FMath::Max((uint32)(Surface.GetDesc().Extent.Y >> Entry.MipIndex), 1u));

	// Back buffers acquire their drawable here.
	ConditionalUpdateBackBuffer(Surface);
	if (ResolveSurface)
	{
		ConditionalUpdateBackBuffer(*ResolveSurface);
	}
	Setup.BoundTargets |= 1 << Index;

	if (!Surface.Texture)
	{
#if PLATFORM_MAC
		UE_LOGF(LogMetal, Warning, "Failed to acquire backbuffer drawable texture for color render target %u; skipping render-pass setup for this frame.", Index);
#endif
		return false;
	}

	// RDG passes -1 for every slice; the attachment then binds slice 0 and layered rendering covers the rest.
	const bool bAllSlices = Entry.ArraySlice == 0xFFFFFFFF;
	if (bAllSlices && IsLayeredRenderTarget(Surface.GetDesc()))
	{
		Setup.ArrayTargets |= 1 << Index;
		Setup.ArrayRenderLayers = FMath::Min(Setup.ArrayRenderLayers, Surface.GetNumFaces());
	}
	else
	{
		Setup.ArrayRenderLayers = 1;
	}

	const FAttachmentActions Actions = ResolveAttachmentActions(Surface, ResolveSurface, GetLoadAction(Entry.Action), GetStoreAction(Entry.Action), false, GetColorAttachmentName(Index));
	MTL::RenderPassColorAttachmentDescriptor* Attachment = Setup.RenderPass.GetColorAttachments()->object(Index);
	ApplyAttachmentActions(Attachment, Surface.Texture.get(), Actions, Entry.MipIndex, bAllSlices ? 0 : Entry.ArraySlice, Surface.GetDesc().IsTexture3D());
	Setup.ColorStore[Index] = Actions.Store;

	const FClearValueBinding& ClearValue = Entry.RenderTarget->GetClearBinding();
	if (ClearValue.ColorBinding == EClearBinding::EColorBound)
	{
		const FLinearColor& ClearColor = ClearValue.GetClearColor();
		Attachment->setClearColor(MTL::ClearColor(ClearColor.R, ClearColor.G, ClearColor.B, ClearColor.A));
	}

	SampleCount = Surface.Texture->sampleCount();
	bHasValidRenderTarget = true;
	bHasValidColorTarget = true;
	return true;
}

void FMetalStateCache::SetupDepthStencilAttachments(FRenderPassSetup& Setup, const FRHIRenderPassInfo::FDepthStencilEntry& Entry)
{
	FMetalSurface& Surface = *GetMetalSurfaceFromRHITexture(Entry.DepthStencilTarget);
	FMetalSurface* ResolveSurface = GetMetalSurfaceFromRHITexture(Entry.ResolveTarget);
	MTL::Texture* Texture = Surface.Texture.get();

	const uint32 Layers = IsLayeredRenderTarget(Surface.GetDesc()) ? Surface.GetNumFaces() : 1;
	if (!Setup.ArrayTargets && Layers > 1)
	{
		METAL_FATAL_ASSERT(Device.SupportsFeature(EMetalFeaturesLayeredRendering), "Layered rendering is unsupported on this device (%d).", Layers);
		RenderTargetArraySize = Layers;
		Setup.RenderPass.SetRenderTargetArrayLength(Layers);
	}

	AccumulateFrameBufferSize(Setup, Surface.GetDesc().Extent.X, Surface.GetDesc().Extent.Y);

	const uint32 DepthSampleCount = Texture->sampleCount();
	if (SampleCount == 0)
	{
		SampleCount = DepthSampleCount;
	}
	else if (SampleCount != DepthSampleCount)
	{
		static bool bLogged = false;
		if (!bLogged)
		{
			UE_LOGF(LogMetal, Error, "Depth-stencil sample count %u does not match the color targets' %u", DepthSampleCount, SampleCount);
			bLogged = true;
		}
	}
	check(SampleCount > 0);

	const EPixelFormat Format = Entry.DepthStencilTarget->GetFormat();
	const bool bHasStencil = Format == PF_X24_G8 || Format == PF_DepthStencil;
	const bool bCombinedFormatUsingStencil = Texture->pixelFormat() != MTL::PixelFormatDepth32Float && Entry.ExclusiveDepthStencil.IsUsingStencil();
	const bool bUsingDepth = Entry.ExclusiveDepthStencil.IsUsingDepth() || bCombinedFormatUsingStencil;
	const bool bUsingStencil = bHasStencil && (Entry.ExclusiveDepthStencil.IsUsingStencil() || Entry.ExclusiveDepthStencil.IsUsingDepth());

	float DepthClearValue = 0.0f;
	uint32 StencilClearValue = 0;
	const FClearValueBinding& ClearValue = Entry.DepthStencilTarget->GetClearBinding();
	if (ClearValue.ColorBinding == EClearBinding::EDepthStencilBound)
	{
		ClearValue.GetDepthStencil(DepthClearValue, StencilClearValue);
	}
	else if (!Setup.ArrayTargets && Layers > 1)
	{
		DepthClearValue = 1.0f;
	}

	ERenderTargetStoreAction DepthStoreAction = GetStoreAction(GetDepthActions(Entry.Action));
	ERenderTargetStoreAction StencilStoreAction = GetStoreAction(GetStencilActions(Entry.Action));
	const bool bResolving = DepthSampleCount > 1 && ResolveSurface && Entry.ResolveTarget != Entry.DepthStencilTarget;

	if (bResolving && bUsingDepth && bUsingStencil
		&& DepthStoreAction != ERenderTargetStoreAction::ENoAction && StencilStoreAction != ERenderTargetStoreAction::ENoAction
		&& (DepthStoreAction == ERenderTargetStoreAction::EStore || StencilStoreAction == ERenderTargetStoreAction::EStore))
	{
		// Depth and stencil of one texture must resolve with the same store action.
		DepthStoreAction = ERenderTargetStoreAction::EStore;
		StencilStoreAction = ERenderTargetStoreAction::EStore;
	}

	// Mac stores a used single-sample depth or stencil plane even when the RHI asked for no store; iOS honours the RHI action,
	// where DontCare costs nothing on tile memory.
	constexpr bool bSingleSampleStoreIfUsed = !PLATFORM_IOS;

	bool bDepthResolves = false;
	if (bUsingDepth)
	{
		const FAttachmentActions Actions = ResolveAttachmentActions(Surface, ResolveSurface, GetLoadAction(GetDepthActions(Entry.Action)), DepthStoreAction, bSingleSampleStoreIfUsed, TEXT("Depth"));
		MTL::RenderPassDepthAttachmentDescriptor* Attachment = MTL::RenderPassDepthAttachmentDescriptor::alloc()->init();
		check(Attachment);

		ApplyAttachmentActions(Attachment, Texture, Actions, 0, 0, false);
		Attachment->setClearDepth(DepthClearValue);

		if (Actions.ResolveTexture)
		{
			Attachment->setDepthResolveFilter(MTL::MultisampleDepthResolveFilterMax);
		}

		bDepthResolves = Actions.ResolveTexture != nullptr;
		Setup.DepthStore = Actions.Store;
		Setup.RenderPass.SetDepthAttachment(Attachment);
		Attachment->release();
		bHasValidRenderTarget = true;
	}

	if (bUsingStencil)
	{
		const FAttachmentActions Actions = ResolveAttachmentActions(Surface, ResolveSurface, GetLoadAction(GetStencilActions(Entry.Action)), StencilStoreAction, bSingleSampleStoreIfUsed, TEXT("Stencil"));
		MTL::RenderPassStencilAttachmentDescriptor* Attachment = MTL::RenderPassStencilAttachmentDescriptor::alloc()->init();
		check(Attachment);

		ApplyAttachmentActions(Attachment, Texture, Actions, 0, 0, false);
		Attachment->setClearStencil(StencilClearValue);

		if (Actions.ResolveTexture)
		{
			Attachment->setStencilResolveFilter(bDepthResolves ? MTL::MultisampleStencilResolveFilterDepthResolvedSample : MTL::MultisampleStencilResolveFilterSample0);
		}

		Setup.StencilStore = Actions.Store;
		Setup.RenderPass.SetStencilAttachment(Attachment);
		Attachment->release();
		bHasValidRenderTarget = true;
	}
}

bool FMetalStateCache::SetRenderPassInfo(FRHIRenderPassInfo const& InRenderTargets, FMetalQueryBufferRef QueryBuffer)
{
	if (!NeedsToSetRenderTarget(InRenderTargets))
	{
		return false;
	}

	RenderPassInfo = InRenderTargets;

	if (RenderPassDesc.IsValid())
	{
		GetUnifiedRenderPassDescriptorPool().ReleaseDescriptor(Device, RenderPassDesc);
	}

	FRenderPassSetup Setup;
	Setup.RenderPass = GetUnifiedRenderPassDescriptorPool().CreateDescriptor(bIsMetal4Device);
	for (MTL::StoreAction& Store : Setup.ColorStore)
	{
		Store = MTL::StoreActionUnknown;
	}

	VisibilityResults = QueryBuffer;
	Setup.RenderPass.SetVisibilityResultBuffer(QueryBuffer ? QueryBuffer->Buffer->GetMTLBuffer() : nullptr);
	if (QueryBuffer != VisibilityResults)
	{
		VisibilityOffset = 0;
	}

	const uint32 PreviousSampleCount = SampleCount;
	SampleCount = 0;
	bIsRenderTargetActive = false;
	bHasValidRenderTarget = false;
	bHasValidColorTarget = false;
	FrameBufferSize = CGSizeMake(0.f, 0.f);

	const uint32 NumColorRenderTargets = RenderPassInfo.GetNumColorRenderTargets();
	if (NumColorRenderTargets == 0 && RenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget == nullptr)
	{
		const uint32 RTWidth = FMath::Max(RenderPassInfo.ResolveRect.X2, GetViewport(0).width);
		const uint32 RTHeight = FMath::Max(RenderPassInfo.ResolveRect.Y2, GetViewport(0).height);

		// Attachment-less passes can bind a PSO whose VS writes render_target_array_index
		// (combined VSM/one-pass-point shadow VS); Metal requires a non-zero length.
		if (Device.SupportsFeature(EMetalFeaturesLayeredRendering))
		{
			Setup.RenderPass.SetRenderTargetArrayLength(1);
		}
		Setup.RenderPass.SetRenderTargetWidth(RTWidth);
		Setup.RenderPass.SetRenderTargetHeight(RTHeight);
		Setup.RenderPass.SetDefaultRasterSampleCount(1);
	}
	else
	{
		Setup.RenderPass.SetRenderTargetWidth(0);
		Setup.RenderPass.SetRenderTargetHeight(0);
	}

	for (uint32 Index = 0; Index < MaxSimultaneousRenderTargets; Index++)
	{
		const FRHIRenderPassInfo::FColorEntry& Entry = RenderPassInfo.ColorRenderTargets[Index];
		if (Index < NumColorRenderTargets && Entry.RenderTarget != nullptr)
		{
			if (!SetupColorAttachment(Setup, Index, Entry))
			{
				SampleCount = PreviousSampleCount;
				return true;
			}
		}
		else
		{
			ColorTargets[Index].SafeRelease();
			ResolveTargets[Index].SafeRelease();
		}
	}

	RenderTargetArraySize = 1;
	if (Setup.ArrayTargets)
	{
		if (!Device.SupportsFeature(EMetalFeaturesLayeredRendering))
		{
			METAL_FATAL_ASSERT(Setup.ArrayRenderLayers != 1, "Layered rendering is unsupported on this device (%d).", Setup.ArrayRenderLayers);
		}
		else
		{
			METAL_FATAL_ASSERT(Setup.ArrayTargets == Setup.BoundTargets, "All color render targets must be layered when performing multi-layered rendering under Metal (%d != %d).", Setup.ArrayTargets, Setup.BoundTargets);
			RenderTargetArraySize = Setup.ArrayRenderLayers;
			Setup.RenderPass.SetRenderTargetArrayLength(Setup.ArrayRenderLayers);
		}
	}

	if (RenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget != nullptr)
	{
		SetupDepthStencilAttachments(Setup, RenderPassInfo.DepthStencilRenderTarget);
	}

	// Deferred store actions are applied at the end of encoding; memoryless attachments already carry theirs.
	for (uint32 Index = 0; Index < MaxSimultaneousRenderTargets; ++Index)
	{
		ColorStore[Index] = Setup.ColorStore[Index];
	}
	DepthStore = Setup.DepthStore;
	StencilStore = Setup.StencilStore;

	if (SampleCount == 0)
	{
		SampleCount = 1;
	}

	bIsRenderTargetActive = bHasValidRenderTarget;
	if (bHasValidRenderTarget)
	{
		// Retain and/or release the depth-stencil surface in case it is a temporary surface for a draw call that writes to depth without a depth/stencil buffer bound.
		DepthStencilSurface = RenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget;
		DepthStencilResolve = RenderPassInfo.DepthStencilRenderTarget.ResolveTarget;
	}
	else
	{
		DepthStencilSurface.SafeRelease();
		DepthStencilResolve.SafeRelease();
	}

	RenderPassDesc = Setup.RenderPass;
	return true;
}

void FMetalStateCache::InvalidateRenderTargets(void)
{
	bHasValidRenderTarget = false;
	bHasValidColorTarget = false;
	bIsRenderTargetActive = false;
}

void FMetalStateCache::SetRenderTargetsActive(bool const bActive)
{
	bIsRenderTargetActive = bActive;
}

static bool MTLViewportEqual(MTL::Viewport const& Left, MTL::Viewport const& Right)
{
	return FMath::IsNearlyEqual(Left.originX, Right.originX) &&
			FMath::IsNearlyEqual(Left.originY, Right.originY) &&
			FMath::IsNearlyEqual(Left.width, Right.width) &&
			FMath::IsNearlyEqual(Left.height, Right.height) &&
			FMath::IsNearlyEqual(Left.znear, Right.znear) &&
			FMath::IsNearlyEqual(Left.zfar, Right.zfar);
}

void FMetalStateCache::SetViewport(const MTL::Viewport& InViewport)
{
	if (!MTLViewportEqual(Viewport[0], InViewport))
	{
		Viewport[0] = InViewport;
	
		RasterBits |= EMetalRenderFlagViewport;
	}
	
	ActiveViewports = 1;
	
	MTL::ScissorRect Rect;
	
	Rect.x = InViewport.originX;
	Rect.y = InViewport.originY;
	Rect.width = InViewport.width;
	Rect.height = InViewport.height;
	
	SetScissorRect(false, Rect);
}

void FMetalStateCache::SetViewport(uint32 Index, const MTL::Viewport& InViewport)
{
	check(Index < ML_MaxViewports);
	
	if (!MTLViewportEqual(Viewport[Index], InViewport))
	{
		Viewport[Index] = InViewport;
		
		RasterBits |= EMetalRenderFlagViewport;
	}
	
	// There may not be gaps in the viewport array.
	ActiveViewports = Index + 1;
	
	// This always sets the scissor rect because the RHI doesn't bother to expose proper scissor states for multiple viewports.
	// This will have to change if we want to guarantee correctness in the mid to long term.
	{
        MTL::ScissorRect Rect;
		Rect.x = InViewport.originX;
		Rect.y = InViewport.originY;
		Rect.width = InViewport.width;
		Rect.height = InViewport.height;
		SetScissorRect(Index, false, Rect);
	}
}

void FMetalStateCache::SetScissorRect(uint32 Index, bool const bEnable, MTL::ScissorRect const& Rect)
{
	check(Index < ML_MaxViewports);
	if (!MTLScissorRectEqual(Scissor[Index], Rect))
	{
		// There's no way we can setup the bounds correctly - that must be done by the caller or incorrect rendering & crashes will ensue.
		Scissor[Index] = Rect;
		RasterBits |= EMetalRenderFlagScissorRect;
	}
	
	ActiveScissors = Index + 1;
}

void FMetalStateCache::SetViewports(const MTL::Viewport InViewport[], uint32 Count)
{
	check(Count >= 1 && Count < ML_MaxViewports);
	
	// Check if the count has changed first & if so mark for a rebind
	if (ActiveViewports != Count)
	{
		RasterBits |= EMetalRenderFlagViewport;
		RasterBits |= EMetalRenderFlagScissorRect;
	}
	
	for (uint32 i = 0; i < Count; i++)
	{
		SetViewport(i, InViewport[i]);
	}
	
	ActiveViewports = Count;
}

void FMetalStateCache::SetVertexStream(uint32 const Index, const FMetalBufferPtr& Buffer, FMetalBufferData* Bytes, uint32 const Offset, uint32 const Length)
{
	check(Index < MaxVertexElementCount);
	check(UNREAL_TO_METAL_BUFFER_INDEX(Index) < MaxMetalStreams);

	FMetalBufferBinding& Binding = VertexBuffers[Index];

#if METAL_USE_METAL_SHADER_CONVERTER
	// The bindless path re-registers residency and can re-upload side data per call, so it must run every time.
	const bool bCanSkipRedundantBind = !IsMetalBindlessEnabled();
#else
	const bool bCanSkipRedundantBind = true;
#endif

	if (bCanSkipRedundantBind
		&& Binding.Buffer == Buffer
		&& Binding.Bytes == Bytes
		&& Binding.Offset == Offset
		&& Binding.Length == Length)
	{
		return;
	}

	VertexBuffers[Index].Buffer = Buffer;
	VertexBuffers[Index].Offset = Offset;
	VertexBuffers[Index].Bytes = Bytes;
	VertexBuffers[Index].Length = Length;
#if METAL_RHI_RAYTRACING
	VertexBuffers[Index].AccelerationStructure = nullptr;
#endif

#if METAL_USE_METAL_SHADER_CONVERTER
	FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
	
	if(IsMetalBindlessEnabled())
	{
		// Update GPU VA (assuming the offset has changed since last time).
		if (Buffer || Bytes)
		{
			if (Bytes != nil)
			{
				uint8 const* BytesWithOffset = (((uint8 const*)VertexBuffers[Index].Bytes->Data) + Offset);
				uint32 Len = VertexBuffers[Index].Bytes->Len - Offset;
				
				const FMetalTransientAllocation SideBuffer = IRSideUploadToBuffer(BytesWithOffset, Len);
				CacheOrSkipResourceResidencyUpdate(SideBuffer.Buffer, EMetalShaderStages::Vertex, true);

				VertexBufferVAs[Index].addr = SideBuffer.GPUAddress;
				VertexBufferVAs[Index].length = Length;
			}
			else
			{
				VertexBufferVAs[Index].addr = VertexBuffers[Index].Buffer->GetGPUAddress() + Offset;
				VertexBufferVAs[Index].length = Length;
				CacheOrSkipResourceResidencyUpdate(VertexBuffers[Index].Buffer->GetMTLBuffer(), EMetalShaderStages::Vertex, true);
			}
		}
		else
		{
			VertexBufferVAs[Index].addr = 0;
			VertexBufferVAs[Index].length = 0;
		}
	}
	else
#endif
	{
		SetShaderBuffer(EMetalShaderStages::Vertex, VertexBuffers[Index].Buffer, Bytes, Offset, Length, UNREAL_TO_METAL_BUFFER_INDEX(Index), MTL::ResourceUsageRead);
	}
}

uint32 FMetalStateCache::GetVertexBufferSize(uint32 const Index)
{
	check(Index < MaxVertexElementCount);
	check(UNREAL_TO_METAL_BUFFER_INDEX(Index) < MaxMetalStreams);
	return VertexBuffers[Index].Length;
}

void FMetalStateCache::SetGraphicsPipelineState(FMetalGraphicsPipelineState* State)
{
	if (GraphicsPSO != State)
	{
		GraphicsPSO = State;
				
		DirtyUniformBuffers[EMetalShaderStages::Vertex] = 0xffffffff;
		DirtyUniformBuffers[EMetalShaderStages::Pixel] = 0xffffffff;
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
		DirtyUniformBuffers[EMetalShaderStages::Geometry] = 0xffffffff;
#endif
#if PLATFORM_SUPPORTS_MESH_SHADERS
        DirtyUniformBuffers[EMetalShaderStages::Mesh] = 0xffffffff;
        DirtyUniformBuffers[EMetalShaderStages::Amplification] = 0xffffffff;
#endif

		PipelineBits |= EMetalPipelineFlagPipelineState;
		
        if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelResetOnBind)
        {
            for (uint32 i = 0; i < EMetalShaderStages::Num; i++)
            {
                ShaderBuffers[i].Bound = UINT32_MAX;
                ShaderTextures[i].Bound = FMETALTEXTUREMASK_MAX;
                ShaderSamplers[i].Bound = UINT16_MAX;
            }
        }
		
		SetDepthStencilState(State->DepthStencilState);
		SetRasterizerState(State->RasterizerState);

#if PLATFORM_SUPPORTS_MESH_SHADERS
        if (State->MeshShader)
        {
            for (const auto& PackedGlobalArray : State->MeshShader->Bindings.PackedGlobalArrays)
            {
                ShaderParameters[EMetalShaderStages::Mesh].PrepareGlobalUniforms(CrossCompiler::PackedTypeNameToTypeIndex(PackedGlobalArray.TypeName), PackedGlobalArray.Size);
            }
            
            if (State->AmplificationShader)
            {
                for (const auto& PackedGlobalArray : State->AmplificationShader->Bindings.PackedGlobalArrays)
                {
                    ShaderParameters[EMetalShaderStages::Amplification].PrepareGlobalUniforms(CrossCompiler::PackedTypeNameToTypeIndex(PackedGlobalArray.TypeName), PackedGlobalArray.Size);
                }
            }
        }
        else if (State->VertexShader)
#endif
		{
			for (const auto& PackedGlobalArray : State->VertexShader->Bindings.PackedGlobalArrays)
			{
				ShaderParameters[EMetalShaderStages::Vertex].PrepareGlobalUniforms(CrossCompiler::PackedTypeNameToTypeIndex(PackedGlobalArray.TypeName), PackedGlobalArray.Size);
			}
		}

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
		if (State->GeometryShader)
		{
			for (const auto& PackedGlobalArray : State->GeometryShader->Bindings.PackedGlobalArrays)
			{
				ShaderParameters[EMetalShaderStages::Geometry].PrepareGlobalUniforms(CrossCompiler::PackedTypeNameToTypeIndex(PackedGlobalArray.TypeName), PackedGlobalArray.Size);
			}
		}
#endif

		if (State->PixelShader)
		{
			for (const auto& PackedGlobalArray : State->PixelShader->Bindings.PackedGlobalArrays)
			{
				ShaderParameters[EMetalShaderStages::Pixel].PrepareGlobalUniforms(CrossCompiler::PackedTypeNameToTypeIndex(PackedGlobalArray.TypeName), PackedGlobalArray.Size);
			}
		}
	}
}

FMetalShaderPipeline* FMetalStateCache::GetPipelineState() const
{
	return GraphicsPSO->GetPipeline().Get();
}

EPrimitiveType FMetalStateCache::GetPrimitiveType()
{
	check(IsValidRef(GraphicsPSO));
	return GraphicsPSO->GetPrimitiveType();
}

void FMetalStateCache::BindUniformBuffer(EMetalShaderStages const Freq, uint32 const BufferIndex, FRHIUniformBuffer* BufferRHI)
{
	if (UNLIKELY(BufferIndex >= ML_MaxBuffers))
	{
		check(false);
		// skip of out of bounds writes, intsead of corrupting state
		return;
	}

	if (BoundUniformBuffers[Freq][BufferIndex] != BufferRHI)
	{
		ActiveUniformBuffers.Add(BufferRHI);
		BoundUniformBuffers[Freq][BufferIndex] = BufferRHI;
		DirtyUniformBuffers[Freq] |= 1 << BufferIndex;
	}
}

void FMetalStateCache::SetVisibilityResultMode(MTL::VisibilityResultMode const Mode, NS::UInteger const Offset)
{
	if (VisibilityMode != Mode || VisibilityOffset != Offset)
	{
		VisibilityMode = Mode;
		VisibilityOffset = Offset;
		
		RasterBits |= EMetalRenderFlagVisibilityResultMode;
	}
}

void FMetalStateCache::ConditionalUpdateBackBuffer(FMetalSurface& Surface)
{
	// are we setting the back buffer? if so, make sure we have the drawable
	if (EnumHasAnyFlags(Surface.GetDesc().Flags, TexCreate_Presentable))
	{
		// update the back buffer texture the first time used this frame
		if (Surface.Texture.get() == nullptr)
		{
			// set the texture into the backbuffer
			Surface.GetDrawableTexture();
		}
	}
}

bool FMetalStateCache::NeedsToSetRenderTarget(const FRHIRenderPassInfo& InRenderPassInfo)
{
	// see if our new Info matches our previous Info
	uint32 CurrentNumColorRenderTargets = RenderPassInfo.GetNumColorRenderTargets();
	uint32 NewNumColorRenderTargets = InRenderPassInfo.GetNumColorRenderTargets();
	
	// basic checks
	bool bAllChecksPassed = GetHasValidRenderTarget() && bIsRenderTargetActive && CurrentNumColorRenderTargets == NewNumColorRenderTargets &&
		(InRenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget == RenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget);

	// now check each color target if the basic tests passe
	if (bAllChecksPassed)
	{
		for (int32 RenderTargetIndex = 0; RenderTargetIndex < NewNumColorRenderTargets; RenderTargetIndex++)
		{
			const FRHIRenderPassInfo::FColorEntry& RenderTargetView = InRenderPassInfo.ColorRenderTargets[RenderTargetIndex];
			const FRHIRenderPassInfo::FColorEntry& PreviousRenderTargetView = RenderPassInfo.ColorRenderTargets[RenderTargetIndex];

			// handle simple case of switching textures or mip/slice
			if (RenderTargetView.RenderTarget != PreviousRenderTargetView.RenderTarget ||
				RenderTargetView.ResolveTarget != PreviousRenderTargetView.ResolveTarget ||
				RenderTargetView.MipIndex != PreviousRenderTargetView.MipIndex ||
				RenderTargetView.ArraySlice != PreviousRenderTargetView.ArraySlice)
			{
				bAllChecksPassed = false;
				break;
			}
			
			// it's non-trivial when we need to switch based on load/store action:
			// LoadAction - it only matters what we are switching to in the new one
			//    If we switch to Load, no need to switch as we can re-use what we already have
			//    If we switch to Clear, we have to always switch to a new RT to force the clear
			//    If we switch to DontCare, there's definitely no need to switch
			//    If we switch *from* Clear then we must change target as we *don't* want to clear again.
            if (GetLoadAction(RenderTargetView.Action) == ERenderTargetLoadAction::EClear)
            {
                bAllChecksPassed = false;
                break;
            }
            // StoreAction - this matters what the previous one was **In Spirit**
            //    If we come from Store, we need to switch to a new RT to force the store
            //    If we come from DontCare, then there's no need to switch
            //    @todo metal: However, we basically only use Store now, and don't
            //        care about intermediate results, only final, so we don't currently check the value
            //			if (PreviousRenderTargetView.StoreAction == ERenderTTargetStoreAction::EStore)
            //			{
            //				bAllChecksPassed = false;
            //				break;
            //			}
        }
        
        if (InRenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget && (GetLoadAction(GetDepthActions(InRenderPassInfo.DepthStencilRenderTarget.Action)) == ERenderTargetLoadAction::EClear || GetLoadAction(GetStencilActions(InRenderPassInfo.DepthStencilRenderTarget.Action)) == ERenderTargetLoadAction::EClear))
        {
            bAllChecksPassed = false;
		}
	}

	// if we are setting them to nothing, then this is probably end of frame, and we can't make a framebuffer
	// with nothng, so just abort this (only need to check on single MRT case)
	if (NewNumColorRenderTargets == 1 && InRenderPassInfo.ColorRenderTargets[0].RenderTarget == nullptr &&
		InRenderPassInfo.DepthStencilRenderTarget.DepthStencilTarget == nullptr)
	{
		bAllChecksPassed = true;
	}

	return bAllChecksPassed == false;
}

void FMetalStateCache::SetShaderBuffer(
	  EMetalShaderStages const Frequency
	, const FMetalBufferPtr& Buffer
	, FMetalBufferData* const Bytes
	, NS::UInteger const Offset
	, NS::UInteger const Length
	, NS::UInteger const Index
	, MTL::ResourceUsage const Usage
	, EPixelFormat const Format
	, NS::UInteger const ElementRowPitch
	, const TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>>& ReferencedResources
)
{
	check(Frequency < EMetalShaderStages::Num);
	if (UNLIKELY(Index >= ML_MaxBuffers))
	{
		check(false);
		// skip of out of bounds writes, intsead of corrupting state
		return;
	}
	
	FMetalBufferBindings& StageBufferBindings = ShaderBuffers[Frequency]; 
	FMetalBufferBinding& CurrentBufferBinding = StageBufferBindings.Buffers[Index];
	
	if (CurrentBufferBinding.Buffer != Buffer ||
		CurrentBufferBinding.Bytes != Bytes ||
		CurrentBufferBinding.Offset != Offset ||
		CurrentBufferBinding.Length != Length ||
		CurrentBufferBinding.ElementRowPitch != ElementRowPitch ||
		CurrentBufferBinding.Usage != Usage ||
		StageBufferBindings.Formats[Index] != Format)
	{
		CurrentBufferBinding.Buffer = Buffer;
		CurrentBufferBinding.Bytes = Bytes;
#if METAL_RHI_RAYTRACING
		CurrentBufferBinding.AccelerationStructure = nullptr;
#endif
		if (!bIsMetal4Device)
		{
			CurrentBufferBinding.ReferencedResources = ReferencedResources;
		}
		CurrentBufferBinding.Offset = Offset;
		CurrentBufferBinding.Length = Length;
		CurrentBufferBinding.ElementRowPitch = ElementRowPitch;
		CurrentBufferBinding.Usage = Usage;
		
		StageBufferBindings.Formats[Index] = Format;
		
		if (Buffer || Bytes)
		{
			StageBufferBindings.Bound |= (1 << Index);
		}
		else
		{
			StageBufferBindings.Bound &= ~(1 << Index);
		}
	}
}

#if METAL_RHI_RAYTRACING
void FMetalStateCache::SetShaderBuffer(EMetalShaderStages const Frequency, FMetalAccelerationStructure* AccelerationStructure, NS::UInteger const Index, TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>> ReferencedResources)
{
	check(Frequency < EMetalShaderStages::Num);
	if (UNLIKELY(Index >= ML_MaxBuffers))
	{
		check(false);
		// skip of out of bounds writes, intsead of corrupting state
		return;
	}

	FMetalBufferBindings& StageBufferBindings = ShaderBuffers[Frequency]; 
	FMetalBufferBinding& CurrentBufferBinding = StageBufferBindings.Buffers[Index];
	
	if (CurrentBufferBinding.AccelerationStructure != AccelerationStructure)
	{
		CurrentBufferBinding.AccelerationStructure = AccelerationStructure;
		CurrentBufferBinding.Buffer = nullptr;
		CurrentBufferBinding.Bytes = nullptr;

		if (!bIsMetal4Device)
		{
			CurrentBufferBinding.ReferencedResources = ReferencedResources;
		}
		CurrentBufferBinding.Offset = 0;
		CurrentBufferBinding.Length = 0;
		CurrentBufferBinding.Usage = MTL::ResourceUsage(0);

		StageBufferBindings.Formats[Index] = PF_Unknown;

		if (AccelerationStructure)
		{
			StageBufferBindings.Bound |= (1 << Index);
		}
		else
		{
			StageBufferBindings.Bound &= ~(1 << Index);
		}
	}
}
#endif // METAL_RHI_RAYTRACING

#if METAL_USE_METAL_SHADER_CONVERTER

void FMetalStateCache::CacheHeapResidency(MTL::Heap* InHeap, EMetalShaderStages const Frequency)
{
	if (bIsMetal4Device)
	{
		return;
	}

	HeapsUsedByStage[Frequency].Add(InHeap);
}

void FMetalStateCache::CacheResourceResidency(MTL::Resource* InResource, EMetalShaderStages const Frequency, bool bReadOnly, bool bForceUseResource)
{
	if (InResource->heap())
	{
		HeapsUsedByStage[Frequency].Add(InResource->heap());
	}
	if (bForceUseResource || !bReadOnly || !InResource->heap())
	{
		TSet<MTL::Resource*>& StageResources = bReadOnly ? ROResourcesByStage[Frequency] : RWResourcesByStage[Frequency];

		if (!StageResources.Contains(InResource))
		{
			StageResources.Add(InResource);
		}
	}
}

void FMetalStateCache::IRMakeSRVResident(EMetalShaderStages const Frequency, const FMetalResourceViewBase& SRV)
{
	if (bIsMetal4Device)
	{
		return;
	}

	if (!IsMetalBindlessEnabled())
	{
		return;
	}
	
    switch (SRV.GetMetalType())
    {
        case FMetalResourceViewBase::EMetalType::Null:
		{
			checkf(false, TEXT("Attempt to bind a null SRV."));
			break;
		}
            
        case FMetalResourceViewBase::EMetalType::TextureView:
        {
            auto const& View = SRV.GetTextureView();
			IRMakeTextureResident(Frequency, View.get());
			
			break;
        }
        case FMetalResourceViewBase::EMetalType::BufferView:
        {
            auto const& View = SRV.GetBufferView();
			CacheOrSkipResourceResidencyUpdate(View.Buffer->GetMTLBuffer(), Frequency, true);
			
			break;
        }            
#if METAL_RHI_RAYTRACING
        case FMetalResourceViewBase::EMetalType::AccelerationStructure:
        {
            FMetalAccelerationStructure* AccelerationStructure = SRV.GetAccelerationStructure();
			CacheOrSkipResourceResidencyUpdate(AccelerationStructure->GetIndirectArgumentBuffer()->GetMTLBuffer(), Frequency, true);
			CacheOrSkipResourceResidencyUpdate(AccelerationStructure->GetHitContributionsBuffer()->GetMTLBuffer(), Frequency, true);
			CacheOrSkipResourceResidencyUpdate(AccelerationStructure->GetAccelerationStructure().get(), Frequency, true);
			
			break;
        }
#endif
    };
}

void FMetalStateCache::IRMakeSRVResident(EMetalShaderStages const Frequency, FMetalShaderResourceView* SRV)
{
	IRMakeSRVResident(Frequency, static_cast<const FMetalResourceViewBase&>(*SRV));
}

void FMetalStateCache::IRMakeUAVResident(EMetalShaderStages const Frequency, const FMetalResourceViewBase& UAV)
{
	if (bIsMetal4Device)
	{
		return;
	}

	if (!IsMetalBindlessEnabled())
	{
		return;
	}

    switch (UAV.GetMetalType())
    {
        case FMetalResourceViewBase::EMetalType::Null:
            checkf(false, TEXT("Attempt to bind a null UAV."));
            break;
            
        case FMetalResourceViewBase::EMetalType::TextureView:
        {
            auto const& View = UAV.GetTextureView();
            
			if (View->buffer())
			{
				CacheOrSkipResourceResidencyUpdate(View->buffer(), Frequency, false);
			}
			else if (View->parentTexture())
			{
				CacheOrSkipResourceResidencyUpdate(View->parentTexture(), Frequency, false);
			}
			
			CacheOrSkipResourceResidencyUpdate(View.get(), Frequency, false);
			break;
        }
            
        case FMetalResourceViewBase::EMetalType::BufferView:
        {
            auto const& View = UAV.GetBufferView();
			CacheOrSkipResourceResidencyUpdate(View.Buffer->GetMTLBuffer(), Frequency, false);
			
			break;
        }
            
        case FMetalResourceViewBase::EMetalType::TextureBufferBacked:
        {
            auto const& View = UAV.GetTextureBufferBacked();
            
			CacheOrSkipResourceResidencyUpdate(View.Buffer->GetMTLBuffer(), Frequency, false);
			CacheOrSkipResourceResidencyUpdate(View.Texture.get(),Frequency, false);

			break;
        }
            
#if METAL_RHI_RAYTRACING
        case FMetalResourceViewBase::EMetalType::AccelerationStructure:
            checkNoEntry(); // not implemented
            break;
#endif
        default:
            checkNoEntry();
            break;
    }
}

void FMetalStateCache::IRMakeUAVResident(EMetalShaderStages const Frequency, FMetalUnorderedAccessView* UAV)
{
	if (IsMetalBindlessEnabled() && !bIsMetal4Device)
	{
		checkf(UAV->GetMetalType() != FMetalResourceViewBase::EMetalType::Null, TEXT("Attempt to bind a null UAV. %s"), *UAV->GetOwnerName().ToString());
	}

	IRMakeUAVResident(Frequency, static_cast<const FMetalResourceViewBase&>(*UAV));
}

void FMetalStateCache::IRMakeTextureResident(EMetalShaderStages const Frequency, MTL::Texture* Texture)
{
	if (bIsMetal4Device)
	{
		return;
	}

	if (Texture->buffer())
	{
		CacheOrSkipResourceResidencyUpdate(Texture->buffer(), Frequency, true);
	}
	else if (Texture->parentTexture())
	{
		CacheOrSkipResourceResidencyUpdate(Texture->parentTexture(), Frequency, true, true);
	}
	
	CacheOrSkipResourceResidencyUpdate(Texture, Frequency, true, true);
}

void FMetalStateCache::IRBindPackedUniforms(EMetalShaderStages const Frequency, int32 Index, uint8 const* Bytes, const uint32 Size)
{
	const FMetalTransientAllocation Allocation = IRSideUploadToBuffer(Bytes, Size);

	CacheOrSkipResourceResidencyUpdate(Allocation.Buffer, Frequency, true);
	check((uint32)Index < TopLevelABNumEntry);
	CBVTable[Frequency][Index] = Allocation.GPUAddress;
}

void FMetalStateCache::IRBindUniformBuffer(EMetalShaderStages const Frequency, int32 Index, FMetalUniformBuffer* UB)
{
	FMetalBuffer* Buffer = UB->BackingBuffer.GetReference();
	CacheOrSkipResourceResidencyUpdate(Buffer->GetMTLBuffer(), Frequency, true);

	check((uint32)Index < TopLevelABNumEntry);
	CBVTable[Frequency][Index] = Buffer->GetGPUAddress();
}
#endif

void FMetalStateCache::SetShaderTexture(EMetalShaderStages const Frequency, MTL::Texture* Texture, NS::UInteger const Index, MTL::ResourceUsage const Usage)
{
	check(Frequency < EMetalShaderStages::Num);
	if (UNLIKELY(Index >= ML_MaxTextures))
	{
		check(false);
		// skip of out of bounds writes, intsead of corrupting state
		return;
	}

#if (PLATFORM_IOS || PLATFORM_TVOS)
	UE_CLOGF(Texture->storageMode() == MTL::StorageModeMemoryless, LogMetal, Fatal, "FATAL: Attempting to bind a memoryless texture. Stage %u Index %llu Texture %ls", Frequency, Index, *NSStringToFString(Texture->description()));
#endif
	
	if (ShaderTextures[Frequency].Textures[Index] != Texture
		|| ShaderTextures[Frequency].Usage[Index] != Usage)
	{
		ShaderTextures[Frequency].Textures[Index] = Texture;
		ShaderTextures[Frequency].Usage[Index] = Usage;
		
		if (Texture)
		{
			ShaderTextures[Frequency].Bound |= (FMetalTextureMask(1) << FMetalTextureMask(Index));
		}
		else
		{
			ShaderTextures[Frequency].Bound &= ~(FMetalTextureMask(1) << FMetalTextureMask(Index));
		}
	}
}

void FMetalStateCache::SetShaderSamplerState(EMetalShaderStages const Frequency, FMetalSamplerState* const Sampler, NS::UInteger const Index)
{
	check(Frequency < EMetalShaderStages::Num);
	if (UNLIKELY(Index >= ML_MaxSamplers))
	{
		check(false);
		// skip of out of bounds writes, intsead of corrupting state
		return;
	}

	if (ShaderSamplers[Frequency].Samplers[Index] != (Sampler ? Sampler->State : nullptr))
	{
		if (Sampler)
		{
#if !PLATFORM_MAC
			ShaderSamplers[Frequency].Samplers[Index] = ((Frequency == EMetalShaderStages::Vertex || Frequency == EMetalShaderStages::Compute) && Sampler->NoAnisoState) ? Sampler->NoAnisoState : Sampler->State;
#else
			ShaderSamplers[Frequency].Samplers[Index] = Sampler->State;
#endif
			ShaderSamplers[Frequency].Bound |= (FMetalSamplerMask(1) << FMetalSamplerMask(Index));
		}
		else
		{
			ShaderSamplers[Frequency].Samplers[Index] = nullptr;
			ShaderSamplers[Frequency].Bound &= ~(FMetalSamplerMask(1) << FMetalSamplerMask(Index));
		}
	}
}

static EMetalShaderStages TranslateShaderStage(CrossCompiler::EShaderStage ShaderStage)
{
	switch (ShaderStage)
	{
	default: checkNoEntry(); [[fallthrough]];
	case CrossCompiler::SHADER_STAGE_PIXEL  : return EMetalShaderStages::Pixel;
	case CrossCompiler::SHADER_STAGE_VERTEX : return EMetalShaderStages::Vertex;
	case CrossCompiler::SHADER_STAGE_COMPUTE: return EMetalShaderStages::Compute;
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    case CrossCompiler::SHADER_STAGE_GEOMETRY: return EMetalShaderStages::Geometry;
#endif
#if PLATFORM_SUPPORTS_MESH_SHADERS
    case CrossCompiler::SHADER_STAGE_MESH: return EMetalShaderStages::Mesh;
    case CrossCompiler::SHADER_STAGE_AMPLIFICATION: return EMetalShaderStages::Amplification;
#endif // PLATFORM_SUPPORTS_MESH_SHADERS
	}
}

void FMetalStateCache::SetShaderResourceView(EMetalShaderStages ShaderStage, uint32 BindIndex, FMetalShaderResourceView* SRV)
{
	if (SRV)
	{
		switch (SRV->GetMetalType())
		{
			case FMetalResourceViewBase::EMetalType::Null:
			{
				checkf(false, TEXT("Attempt to bind a null SRV."));
				break;
			}
			case FMetalResourceViewBase::EMetalType::TextureView:
			{
				SetShaderTexture(ShaderStage, SRV->GetTextureView().get(), BindIndex, MTL::ResourceUsage(MTL::ResourceUsageRead | MTL::ResourceUsageSample));
				break;
			}
			case FMetalResourceViewBase::EMetalType::BufferView:
			{
				auto const& View = SRV->GetBufferView();
				SetShaderBuffer(ShaderStage, View.Buffer, nullptr, View.Offset, View.Size, BindIndex, MTL::ResourceUsageRead);
				break;
			}
			
	#if METAL_RHI_RAYTRACING
			case FMetalResourceViewBase::EMetalType::AccelerationStructure:
			{
				SetShaderBuffer(ShaderStage, SRV->GetAccelerationStructure(), BindIndex, SRV->ReferencedResources);
				break;
			}
	#endif
		}
	}
}

void FMetalStateCache::SetShaderUnorderedAccessView(EMetalShaderStages ShaderStage, uint32 BindIndex, FMetalUnorderedAccessView* UAV)
{
	if (UAV)
	{
        MTL::ResourceUsage const Usage = MTL::ResourceUsage(MTL::ResourceUsageRead |
                                                            MTL::ResourceUsageWrite);

		switch (UAV->GetMetalType())
		{
			case FMetalResourceViewBase::EMetalType::Null:
				checkf(false, TEXT("Attempt to bind a null UAV."));
				break;

			case FMetalResourceViewBase::EMetalType::TextureView:
			{
				SetShaderTexture(ShaderStage, UAV->GetTextureView().get(), BindIndex, Usage);
				break;
			}
			case FMetalResourceViewBase::EMetalType::BufferView:
			{
				auto const& View = UAV->GetBufferView();
				SetShaderBuffer(ShaderStage, View.Buffer, nullptr, View.Offset, View.Size, BindIndex, Usage);
				break;
			}
			case FMetalResourceViewBase::EMetalType::TextureBufferBacked:
			{
				auto const& View = UAV->GetTextureBufferBacked();
				uint32 BytesPerRow = View.Texture->bufferBytesPerRow();
				uint32 ElementsPerRow = BytesPerRow / GPixelFormats[View.Format].BlockBytes;
				
				SetShaderBuffer(ShaderStage, View.Buffer, nullptr, View.Offset, View.Size,
								BindIndex, Usage, static_cast<EPixelFormat>(View.Format), ElementsPerRow);
				SetShaderTexture(ShaderStage, View.Texture.get(), BindIndex, Usage);
				break;
			}
				
	#if METAL_RHI_RAYTRACING
			case FMetalResourceViewBase::EMetalType::AccelerationStructure:
			{
				checkNoEntry(); // not implemented
				break;
			}
	#endif
		}
	}
}

template <class ShaderType>
void FMetalStateCache::SetResourcesFromTables(ShaderType Shader, CrossCompiler::EShaderStage ShaderStage, RHIValidation::FTracker* Tracker)
{
	checkSlow(Shader);
	
	EMetalShaderStages Frequency = TranslateShaderStage(ShaderStage);

	struct FUniformResourceBinder
	{
		FMetalStateCache& StateCache;
		EMetalShaderStages Frequency;

		void SetUAV(FRHIUnorderedAccessView* UAV, uint8 Index)
		{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
			if(IsMetalBindlessEnabled())
			{
				StateCache.IRMakeUAVResident(Frequency, static_cast<FMetalUnorderedAccessView*>(UAV));
			}
			else
#endif
			{
				StateCache.SetShaderUnorderedAccessView(Frequency, Index, static_cast<FMetalUnorderedAccessView*>(UAV));
			}
		}

		void SetSRV(FRHIShaderResourceView* SRV, uint8 Index)
		{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
			if(IsMetalBindlessEnabled())
			{
				StateCache.IRMakeSRVResident(Frequency, static_cast<FMetalShaderResourceView*>(SRV));
			}
			else
#endif
			{
				StateCache.SetShaderResourceView(Frequency, Index, static_cast<FMetalShaderResourceView*>(SRV));
			}
		}

		void SetTexture(FRHITexture* Texture, uint8 Index)
		{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
			if(IsMetalBindlessEnabled())
			{
				StateCache.IRMakeTextureResident(Frequency, GetMetalSurfaceFromRHITexture(Texture)->Texture.get());
			}
			else
#endif
			{
				
				StateCache.SetShaderTexture(Frequency,
											GetMetalSurfaceFromRHITexture(Texture)->Texture.get(),
											Index,
											MTL::ResourceUsage(MTL::ResourceUsageRead | MTL::ResourceUsageSample));
			}
		}

		void SetSampler(FRHISamplerState* Sampler, uint8 Index)
		{
			if(!IsMetalBindlessEnabled())
			{
				StateCache.SetShaderSamplerState(Frequency, static_cast<FMetalSamplerState*>(Sampler), Index);
			}
		}

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		void SetResourceCollection(FRHIResourceCollection* ResourceCollection, uint32 Index)
		{
			FMetalResourceCollection* MetalResourceCollection = ResourceCast(ResourceCollection);
			SetSRV(MetalResourceCollection->GetShaderResourceView(), Index);
		}

		void SetDescriptorRange(FRHIDescriptorRange* DescriptorRange, uint8 Index)
		{
			static_cast<FMetalDescriptorRange*>(DescriptorRange)->MakeResident(StateCache, Frequency);
		}
#endif
	};

	if (bIsMetal4Device && IsMetalBindlessEnabled())
	{
		UE::RHI::Private::SetUniformBufferResourcesFromTables<FUniformResourceBinder, FRHIUniformBuffer*[ML_MaxBuffers], uint32, /*bFullyBindless*/ true>(
			  FUniformResourceBinder { *this, Frequency }
			, *Shader
			, DirtyUniformBuffers[Frequency]
			, BoundUniformBuffers[Frequency]
#if ENABLE_RHI_VALIDATION
			, Tracker
#endif
		);

		return;
	}

	UE::RHI::Private::SetUniformBufferResourcesFromTables(
		  FUniformResourceBinder { *this, Frequency }
		, *Shader
		, DirtyUniformBuffers[Frequency]
		, BoundUniformBuffers[Frequency]
#if ENABLE_RHI_VALIDATION
		, Tracker
#endif
	);
}

#if METAL_USE_METAL_SHADER_CONVERTER
FMetalTransientAllocation FMetalStateCache::IRSideUploadToBuffer(void const* Content, uint64 Size)
{
	FMetalTempAllocator* Allocator = Device.GetUniformAllocator();

	const FMetalTransientAllocation Allocation = Allocator->AllocateTransient(Size);
	memcpy(Allocation.Contents, Content, Size);

	return Allocation;
}

template<EMetalShaderStages Frequency, MTL::FunctionType FunctionType, typename TEnc>
void FMetalStateCache::FlushUsedResources(TEnc* Encoder)
{
	if constexpr (TEnc::bIsMetal4)
	{
		return;
	}

	MTL::RenderStages RenderStage = (MTL::RenderStages)0;
	switch (FunctionType)
	{
		case MTL::FunctionTypeVertex:
			RenderStage |= MTLRenderStageVertex;
			break;
		case MTL::FunctionTypeFragment:
			RenderStage |= MTLRenderStageFragment;
			break;
#if PLATFORM_SUPPORTS_MESH_SHADERS
		case MTL::FunctionTypeMesh:
			RenderStage |= MTLRenderStageMesh;
			break;
		case MTL::FunctionTypeObject:
			RenderStage |= MTLRenderStageObject;
			break;
#endif
		default:
			break;
	};

	if (!HeapsUsedByStage[Frequency].IsEmpty())
	{
		Encoder->UseHeaps(HeapsUsedByStage[Frequency].Array(), FunctionType);
	}

	if (!ROResourcesByStage[Frequency].IsEmpty())
	{
		Encoder->UseResources(ROResourcesByStage[Frequency].Array(), MTL::ResourceUsageRead, RenderStage);
	}
		
	if (!RWResourcesByStage[Frequency].IsEmpty())
	{
		Encoder->UseResources(RWResourcesByStage[Frequency].Array(), MTL::ResourceUsage(MTL::ResourceUsageRead | MTL::ResourceUsageWrite), RenderStage);
	}
	HeapsUsedByStage[Frequency].Reset();
	ROResourcesByStage[Frequency].Reset();
	RWResourcesByStage[Frequency].Reset();
}

template<class ShaderType, EMetalShaderStages Frequency, MTL::FunctionType FunctionType, typename TEnc>
void FMetalStateCache::IRBindResourcesToEncoder(ShaderType Shader, TEnc* Encoder)
{ 	
	FlushUsedResources<Frequency, FunctionType>(Encoder);
	
    // Bind Standard/Sampler descriptor heaps.
    FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
	
	if(!OverriddenDescriptorHeap)
	{
		BindlessDescriptorManager->BindDescriptorHeapsToEncoder(Encoder, FunctionType, Frequency);
	}
	else
	{
		OverriddenDescriptorHeap->BindToEncoder(Encoder, FunctionType, kIRStandardHeapBindPoint);
	}

	FMetalStaticSamplers* StaticSamplersTable = Device.GetStaticSamplers();
	const uint64 StaticSamplersTableVA = StaticSamplersTable->GetGPUAddress();

	check(Shader->Bindings.RSNumCBVs < TopLevelABNumEntry);
	CBVTable[Frequency][Shader->Bindings.RSNumCBVs] = StaticSamplersTableVA;
	
    // Bind CBV Table
    Encoder->SetShaderBytes(FunctionType, (const uint8*)CBVTable[Frequency], sizeof(uint64) * (Shader->Bindings.RSNumCBVs+1), kIRArgumentBufferBindPoint);
}

template<typename TEnc>
void FMetalStateCache::IRMapVertexBuffers(TEnc* CommandEncoder, bool bBindForMeshShaders)
{
#if PLATFORM_SUPPORTS_MESH_SHADERS
    if (bBindForMeshShaders)
    {
		CommandEncoder->SetShaderBytes(MTL::FunctionTypeMesh, (const uint8*)VertexBufferVAs, sizeof(VertexBufferVAs), kIRVertexBufferBindPoint);
		CommandEncoder->SetShaderBytes(MTL::FunctionTypeObject, (const uint8*)VertexBufferVAs, sizeof(VertexBufferVAs), kIRVertexBufferBindPoint);
    }
    else
#endif
    {
		if(bIsMetal4Device)
		{
			CommandEncoder->SetShaderBytes(MTL::FunctionType::FunctionTypeVertex, (const uint8*)VertexBufferVAs, sizeof(VertexBufferVAs), kIRVertexBufferBindPoint);
		}
		else
		{
			MTL::RenderCommandEncoder* Encoder = CommandEncoder->GetRenderCommandEncoder();
			Encoder->setVertexBytes(VertexBufferVAs, sizeof(VertexBufferVAs), kIRVertexBufferBindPoint);
		}
    }
}
#endif

template<typename TEnc>
void FMetalStateCache::CommitRenderResources(TEnc* Raster, RHIValidation::FTracker* Tracker)
{
	check(IsValidRef(GraphicsPSO));
    
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    bool bIsUsingGeometryEmulation = IsValidRef(GraphicsPSO->GeometryShader);
#endif
        
#if PLATFORM_SUPPORTS_MESH_SHADERS
    if (IsValidRef(GraphicsPSO->MeshShader))
    {
        SetResourcesFromTables(GraphicsPSO->MeshShader, CrossCompiler::SHADER_STAGE_MESH, Tracker);
        GetShaderParameters(EMetalShaderStages::Mesh).CommitPackedGlobals(this, Raster, EMetalShaderStages::Mesh, GraphicsPSO->MeshShader->Bindings);
        IRBindResourcesToEncoder<FMetalMeshShader*, EMetalShaderStages::Mesh, MTL::FunctionTypeMesh>(GraphicsPSO->MeshShader, Raster);
        
        if (IsValidRef(GraphicsPSO->AmplificationShader))
        {
            SetResourcesFromTables(GraphicsPSO->AmplificationShader, CrossCompiler::SHADER_STAGE_AMPLIFICATION, Tracker);
            GetShaderParameters(EMetalShaderStages::Amplification).CommitPackedGlobals(this, Raster, EMetalShaderStages::Amplification, GraphicsPSO->AmplificationShader->Bindings);
            IRBindResourcesToEncoder<FMetalAmplificationShader*, EMetalShaderStages::Amplification, MTL::FunctionTypeObject>(GraphicsPSO->AmplificationShader, Raster);
        }
    }
    else
#endif
    {
        SetResourcesFromTables(GraphicsPSO->VertexShader, CrossCompiler::SHADER_STAGE_VERTEX, Tracker);
        GetShaderParameters(EMetalShaderStages::Vertex).CommitPackedGlobals(this, Raster, EMetalShaderStages::Vertex, GraphicsPSO->VertexShader->Bindings);
#if METAL_USE_METAL_SHADER_CONVERTER
		if(IsMetalBindlessEnabled())
		{
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
			if (bIsUsingGeometryEmulation)
			{
				IRBindResourcesToEncoder<FMetalVertexShader*, EMetalShaderStages::Vertex, MTL::FunctionTypeObject>(GraphicsPSO->VertexShader, Raster);
			}
			else
#endif
			{
				IRBindResourcesToEncoder<FMetalVertexShader*, EMetalShaderStages::Vertex, MTL::FunctionTypeVertex>(GraphicsPSO->VertexShader, Raster);
			}
		}
#endif
    }
    
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    if (IsValidRef(GraphicsPSO->GeometryShader))
    {
        SetResourcesFromTables(GraphicsPSO->GeometryShader, CrossCompiler::SHADER_STAGE_GEOMETRY, Tracker);
        GetShaderParameters(EMetalShaderStages::Geometry).CommitPackedGlobals(this, Raster, EMetalShaderStages::Geometry, GraphicsPSO->GeometryShader->Bindings);
#if METAL_USE_METAL_SHADER_CONVERTER
		if(IsMetalBindlessEnabled())
		{
			IRBindResourcesToEncoder<FMetalGeometryShader*, EMetalShaderStages::Geometry, MTL::FunctionTypeMesh>(GraphicsPSO->GeometryShader, Raster);
		}
#endif
	}
#endif
        
    if (IsValidRef(GraphicsPSO->PixelShader))
    {
    	SetResourcesFromTables(GraphicsPSO->PixelShader, CrossCompiler::SHADER_STAGE_PIXEL, Tracker);
        GetShaderParameters(EMetalShaderStages::Pixel).CommitPackedGlobals(this, Raster, EMetalShaderStages::Pixel, GraphicsPSO->PixelShader->Bindings);
#if METAL_USE_METAL_SHADER_CONVERTER
		if(IsMetalBindlessEnabled())
		{
			IRBindResourcesToEncoder<FMetalPixelShader*, EMetalShaderStages::Pixel, MTL::FunctionTypeFragment>(GraphicsPSO->PixelShader, Raster);
		}
#endif
    }
}

template<typename TEnc>
void FMetalStateCache::CommitComputeResources(TEnc* Compute, RHIValidation::FTracker* Tracker)
{
	check(IsValidRef(ComputeShader));

	SetResourcesFromTables(ComputeShader, CrossCompiler::SHADER_STAGE_COMPUTE, Tracker);
	
	if(!OverriddenDescriptorHeap)
	{
		GetShaderParameters(EMetalShaderStages::Compute).CommitPackedGlobals(this, Compute, EMetalShaderStages::Compute, ComputeShader->Bindings);
	}
	
#if METAL_USE_METAL_SHADER_CONVERTER
	if(IsMetalBindlessEnabled())
	{
		IRBindResourcesToEncoder<FMetalComputeShader*, EMetalShaderStages::Compute, MTL::FunctionTypeKernel>(ComputeShader, Compute);
	}
#endif
}

#if METAL_USE_METAL_SHADER_CONVERTER
template<typename TEnc>
FMetalTransientAllocation FMetalStateCache::BuildComputeTopLevelArgumentBuffer(TEnc* Compute, RHIValidation::FTracker* Tracker)
{
	check(IsValidRef(ComputeShader));
	check(IsMetalBindlessEnabled() && OverriddenDescriptorHeap == nullptr);

	SetResourcesFromTables(ComputeShader, CrossCompiler::SHADER_STAGE_COMPUTE, Tracker);
	GetShaderParameters(EMetalShaderStages::Compute).CommitPackedGlobals(this, Compute, EMetalShaderStages::Compute, ComputeShader->Bindings);

	const uint32 NumCBVs = ComputeShader->Bindings.RSNumCBVs;
	check(NumCBVs < TopLevelABNumEntry);
	uint64* ComputeCBVTable = CBVTable[(uint32)EMetalShaderStages::Compute];
	ComputeCBVTable[NumCBVs] = Device.GetStaticSamplers()->GetGPUAddress();

	return IRSideUploadToBuffer(ComputeCBVTable, sizeof(uint64) * (NumCBVs + 1));
}
#endif

void FMetalStateCache::StartRenderPass(const FRHIRenderPassInfo& InInfo, FMetalQueryBufferRef QueryBuffer, FMetalRenderPassDesc InDesc, bool bInIsParallelContext)
{
	bIsParallelContext = bInIsParallelContext;
	
	FRHIRenderPassInfo Info = InInfo;
	
	ERenderTargetActions DepthActions = GetDepthActions(Info.DepthStencilRenderTarget.Action);
	ERenderTargetActions StencilActions = GetStencilActions(Info.DepthStencilRenderTarget.Action);
	ERenderTargetLoadAction DepthLoadAction = GetLoadAction(DepthActions);
	ERenderTargetStoreAction DepthStoreAction = GetStoreAction(DepthActions);
	ERenderTargetLoadAction StencilLoadAction = GetLoadAction(StencilActions);
	ERenderTargetStoreAction StencilStoreAction = GetStoreAction(StencilActions);

	// Multisampled attachments take the RHI's actions as-is; their resolve depends on them.
	if (Info.DepthStencilRenderTarget.DepthStencilTarget && Info.DepthStencilRenderTarget.DepthStencilTarget->GetNumSamples() == 1)
	{	
		if (DepthLoadAction != ERenderTargetLoadAction::EClear)
		{
			DepthLoadAction = ERenderTargetLoadAction::ELoad;
		}
		if (Info.DepthStencilRenderTarget.ExclusiveDepthStencil.IsDepthWrite())
		{
			DepthStoreAction = ERenderTargetStoreAction::EStore;
		}

		if (StencilLoadAction != ERenderTargetLoadAction::EClear)
		{
			StencilLoadAction = ERenderTargetLoadAction::ELoad;
		}
		if (Info.DepthStencilRenderTarget.ExclusiveDepthStencil.IsStencilWrite())
		{
			StencilStoreAction = ERenderTargetStoreAction::EStore;
		}
		
		DepthActions = MakeRenderTargetActions(DepthLoadAction, DepthStoreAction);
		StencilActions = MakeRenderTargetActions(StencilLoadAction, StencilStoreAction);
		Info.DepthStencilRenderTarget.Action = MakeDepthStencilTargetActions(DepthActions, StencilActions);
	}
	
	for (int32 RenderTargetIndex = 0; RenderTargetIndex < Info.GetNumColorRenderTargets(); RenderTargetIndex++)
	{
		FRHIRenderPassInfo::FColorEntry& RenderTargetView = Info.ColorRenderTargets[RenderTargetIndex];
		if (RenderTargetView.RenderTarget && RenderTargetView.RenderTarget->GetNumSamples() > 1)
		{
			continue;
		}
		ERenderTargetLoadAction LoadAction = GetLoadAction(RenderTargetView.Action);
		ERenderTargetStoreAction StoreAction = GetStoreAction(RenderTargetView.Action);
		
		if (LoadAction == ERenderTargetLoadAction::EClear)
		{
			StoreAction = ERenderTargetStoreAction::EStore;
		}
		else
		{
			LoadAction = ERenderTargetLoadAction::ELoad;
		}
		RenderTargetView.Action = MakeRenderTargetActions(LoadAction, StoreAction);
	}
	
	check(!bIsParallelContext || InDesc.IsValid());

	InvalidateRenderTargets();
	if(InDesc.IsValid())
	{
		RenderPassDesc = InDesc;
	}
	else
	{
		SetRenderPassInfo(Info, QueryBuffer);
	}
}

void FMetalStateCache::EndRenderPass()
{
	if(bIsParallelContext)
	{
		RenderPassDesc.Reset();
		bIsParallelContext = false;
	}
}

void FMetalStateCache::SetStateDirty(void)
{	
	RasterBits = UINT32_MAX;
    PipelineBits = EMetalPipelineFlagMask;
	for (uint32 i = 0; i < EMetalShaderStages::Num; i++)
	{
		ShaderBuffers[i].Bound = UINT32_MAX;
		ShaderTextures[i].Bound = FMETALTEXTUREMASK_MAX;
		ShaderSamplers[i].Bound = UINT16_MAX;
	}
}

void FMetalStateCache::SetShaderBufferDirty(EMetalShaderStages const Frequency, NS::UInteger const Index)
{
	if (UNLIKELY(Index >= ML_MaxBuffers))
	{
		check(false);
		return;
	}

	ShaderBuffers[Frequency].Bound |= (FMetalBufferMask(1) << FMetalBufferMask(Index));
}

template<typename TEnc>
void FMetalStateCache::SetRenderStoreActions(TEnc* CommandEncoder)
{
	check(CommandEncoder->IsRenderCommandEncoderActive() || CommandEncoder->IsParallelRenderCommandEncoderActive());
	CommandEncoder->SetRenderPassStoreActions(ColorStore, DepthStore, StencilStore);
}

template<typename TEnc>
void FMetalStateCache::SetRenderState(TEnc* CommandEncoder)
{
	SCOPE_CYCLE_COUNTER(STAT_MetalSetRenderStateTime);
	
	if (RasterBits)
	{
		if (RasterBits & EMetalRenderFlagViewport)
		{
			CommandEncoder->SetViewport(Viewport, ActiveViewports);
		}
		if (RasterBits & EMetalRenderFlagFrontFacingWinding)
		{
			CommandEncoder->SetFrontFacingWinding(MTL::WindingCounterClockwise);
		}
		if (RasterBits & EMetalRenderFlagCullMode)
		{
			check(IsValidRef(RasterizerState));
			CommandEncoder->SetCullMode(TranslateCullMode(RasterizerState->State.CullMode));
		}
		if (RasterBits & EMetalRenderFlagDepthBias)
		{
			check(IsValidRef(RasterizerState));
			CommandEncoder->SetDepthBias(RasterizerState->State.DepthBias, RasterizerState->State.SlopeScaleDepthBias, FLT_MAX);
		}
		if ((RasterBits & EMetalRenderFlagScissorRect))
		{
			CommandEncoder->SetScissorRect(Scissor, ActiveScissors);
		}
		if (RasterBits & EMetalRenderFlagTriangleFillMode)
		{
			check(IsValidRef(RasterizerState));
			CommandEncoder->SetTriangleFillMode(TranslateFillMode(RasterizerState->State.FillMode));
		}
		if (RasterBits & EMetalRenderFlagBlendColor)
		{
			CommandEncoder->SetBlendColor(BlendFactor.R, BlendFactor.G, BlendFactor.B, BlendFactor.A);
		}
		if (RasterBits & EMetalRenderFlagDepthStencilState)
		{
			check(IsValidRef(DepthStencilState));
            
            if (DepthStencilState && RenderPassDesc.IsValid() && Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
            {
                METAL_FATAL_ASSERT(DepthStencilState->bIsDepthWriteEnabled == false || (RenderPassDesc.GetDepthAttachment() && RenderPassDesc.GetDepthAttachment()->texture()) , "Attempting to set a depth-stencil state that writes depth but no depth texture is configured!\nState: %ls\nRender Pass: %ls", *NSStringToFString(DepthStencilState->State->description()), *NSStringToFString(RenderPassDesc.GetDescription()));
                METAL_FATAL_ASSERT(DepthStencilState->bIsStencilWriteEnabled == false || (RenderPassDesc.GetStencilAttachment() && RenderPassDesc.GetStencilAttachment()->texture()), "Attempting to set a depth-stencil state that writes stencil but no stencil texture is configured!\nState: %ls\nRender Pass: %ls", *NSStringToFString(DepthStencilState->State->description()), *NSStringToFString(RenderPassDesc.GetDescription()));
            }
            
			CommandEncoder->SetDepthStencilState(DepthStencilState ? DepthStencilState->State : nullptr);
		}
		if (RasterBits & EMetalRenderFlagStencilReferenceValue)
		{
			CommandEncoder->SetStencilReferenceValue(StencilRef);
		}
		if (RasterBits & EMetalRenderFlagVisibilityResultMode)
		{
			CommandEncoder->SetVisibilityResultMode(VisibilityMode, VisibilityOffset);
		}
		if (RasterBits & EMetalRenderFlagDepthClipMode)
		{
			check(IsValidRef(RasterizerState));
			CommandEncoder->SetDepthClipMode(TranslateDepthClipMode(RasterizerState->State.DepthClipMode));
		}
		RasterBits = 0;
	}
}

void FMetalStateCache::EnsureTextureAndType(EMetalShaderStages Stage, uint32 Index, const TMap<uint8, uint8>& TexTypes) const
{
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
	if (ShaderTextures[Stage].Textures[Index])
	{
		if (ShaderTextures[Stage].Textures[Index]->textureType() != TexTypes.FindRef(Index))
		{
			ensureMsgf(0, TEXT("Mismatched texture type: EMetalShaderStages %d, Index %d, ShaderTextureType %d != TexTypes %d"), (uint32)Stage, Index, (uint32)ShaderTextures[Stage].Textures[Index]->textureType(), (uint32)TexTypes.FindRef(Index));
		}
	}
	else
	{
		ensureMsgf(0, TEXT("NULL texture: EMetalShaderStages %d, Index %d"), (uint32)Stage, Index);
	}
#endif
}

/** Validates the pipeline/binding state */
bool FMetalStateCache::ValidateFunctionBindings(FMetalShaderPipeline* Pipeline, EMetalShaderFrequency Frequency, uint8 SideTableIndex)
{
    bool bOK = true;
    
#if METAL_DEBUG_OPTIONS
    
    if (!Pipeline->RenderPipelineReflection) 
    {
        return true;
    }
    
    if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelConditionalSubmit)
    {
        check(Pipeline);
        
        MTLRenderPipelineReflectionPtr Reflection = Pipeline->RenderPipelineReflection;
        check(Reflection);
        if (@available(macOS 13.0, iOS 16.0, *))
        {
            NS::Array* Bindings = nullptr;
            switch(Frequency)
            {
                case EMetalShaderVertex:
                {
                    Bindings = Reflection->vertexBindings();
                    break;
                }
                case EMetalShaderFragment:
                {
                    Bindings = Reflection->fragmentBindings();
                    break;
                }
                default:
                    check(false);
                    break;
            }
            
            for (uint32 i = 0; i < Bindings->count(); i++)
            {
                MTL::Binding* Binding = (MTL::Binding*)Bindings->object(i);
                check(Binding);
                switch(Binding->type())
                {
                    case MTL::BindingTypeBuffer:
                    {
                        checkf(Binding->index() < ML_MaxBuffers, TEXT("Metal buffer index exceeded!"));
                        
                        if (Pipeline->ResourceMask[Frequency].BufferMask & (1 << Binding->index()))
                        {
                            if (ShaderBuffers[Frequency].Buffers[Binding->index()].Buffer == nullptr && ShaderBuffers[Frequency].Buffers[Binding->index()].Bytes == nullptr)
                            {
                                bOK = false;
                                UE_LOGF(LogMetal, Warning, "Unbound buffer at Metal index %u which will crash the driver: %ls", (uint32)Binding->index(), *NSStringToFString(Binding->description()));
                            }
                        }
                        break;
                    }
                    case MTL::BindingTypeThreadgroupMemory:
                    {
                        break;
                    }
                    case MTL::BindingTypeTexture:
                    {
                        MTL::TextureBinding* TextureBinding = (MTL::TextureBinding*)Bindings->object(i);

                        checkf(Binding->index() < ML_MaxTextures, TEXT("Metal texture index exceeded!"));
                        if (ShaderTextures[Frequency].Textures[Binding->index()] == nullptr)
                        {
                            bOK = false;
                            UE_LOGF(LogMetal, Warning, "Unbound texture at Metal index %u which will crash the driver: %ls", (uint32)Binding->index(), *NSStringToFString(Binding->description()));
                        }
                        else if (ShaderTextures[Frequency].Textures[Binding->index()]->textureType() != TextureBinding->textureType())
                        {
                            bOK = false;
                            UE_LOGF(LogMetal, Warning, "Incorrect texture type bound at Metal index %u which will crash the driver: %ls\n%ls",
                                   (uint32)Binding->index(), *NSStringToFString(Binding->description()), *NSStringToFString(ShaderTextures[Frequency].Textures[Binding->index()]->description()));
                        }
                        break;
                    }
                    case MTL::BindingTypeSampler:
                    {
                        checkf(Binding->index() < ML_MaxSamplers, TEXT("Metal sampler index exceeded!"));
                        if (ShaderSamplers[Frequency].Samplers[Binding->index()] == nullptr)
                        {
                            bOK = false;
                            UE_LOGF(LogMetal, Warning, "Unbound sampler at Metal index %u which will crash the driver: %ls", (uint32)Binding->index(), *NSStringToFString(Binding->description()));
                        }
                        break;
                    }
                    default:
                        check(false);
                        break;
                }
            }
        }
        else
        {
            NS::Array* Arguments = nullptr;
            switch(Frequency)
            {
                case EMetalShaderVertex:
                {
                    Arguments = Reflection->vertexArguments();
                    break;
                }
                case EMetalShaderFragment:
                {
                    Arguments = Reflection->fragmentArguments();
                    break;
                }
                default:
                    check(false);
                    break;
            }
            
            for (uint32 i = 0; i < Arguments->count(); i++)
            {
                MTL::Argument* Arg = (MTL::Argument*)Arguments->object(i);
                check(Arg);
                switch(Arg->type())
                {
                    case MTL::ArgumentTypeBuffer:
                    {
                        checkf(Arg->index() < ML_MaxBuffers, TEXT("Metal buffer index exceeded!"));
                        if (NSStringToFString(Arg->name()) != TEXT("BufferSizes") && Arg->index() != SideTableIndex)
                        {
                            if (ShaderBuffers[Frequency].Buffers[Arg->index()].Buffer == nullptr && ShaderBuffers[Frequency].Buffers[Arg->index()].Bytes == nullptr)
                            {
                                bOK = false;
                                UE_LOGF(LogMetal, Warning, "Unbound buffer at Metal index %u which will crash the driver: %ls", (uint32)Arg->index(), *NSStringToFString(Arg->description()));
                            }
                        }
                        break;
                    }
                    case MTL::ArgumentTypeThreadgroupMemory:
                    {
                        break;
                    }
                    case MTL::ArgumentTypeTexture:
                    {
                        checkf(Arg->index() < ML_MaxTextures, TEXT("Metal texture index exceeded!"));
                        if (ShaderTextures[Frequency].Textures[Arg->index()] == nullptr)
                        {
                            bOK = false;
                            UE_LOGF(LogMetal, Warning, "Unbound texture at Metal index %u which will crash the driver: %ls", (uint32)Arg->index(), *NSStringToFString(Arg->description()));
                        }
                        else if (ShaderTextures[Frequency].Textures[Arg->index()]->textureType() != Arg->textureType())
                        {
                            bOK = false;
                            UE_LOGF(LogMetal, Warning, "Incorrect texture type bound at Metal index %u which will crash the driver: %ls\n%ls", (uint32)Arg->index(), *NSStringToFString(Arg->description()), *NSStringToFString(ShaderTextures[Frequency].Textures[Arg->index()]->description()));
                        }
                        break;
                    }
                    case MTL::ArgumentTypeSampler:
                    {
                        checkf(Arg->index() < ML_MaxSamplers, TEXT("Metal sampler index exceeded!"));
                        if (ShaderSamplers[Frequency].Samplers[Arg->index()] == nullptr)
                        {
                            bOK = false;
                            UE_LOGF(LogMetal, Warning, "Unbound sampler at Metal index %u which will crash the driver: %ls", (uint32)Arg->index(), *NSStringToFString(Arg->description()));
                        }
                        break;
                    }
                    default:
                        check(false);
                        break;
                }
            }
        }
    }
#endif
    return bOK;
}

void FMetalStateCache::Validate()
{
#if METAL_DEBUG_OPTIONS
    FMetalShaderPipeline* Pipeline = GetPipelineState();
	
    bool bOK = ValidateFunctionBindings(Pipeline, EMetalShaderVertex, GraphicsPSO->VertexShader->SideTableBinding);
    if (!bOK)
    {
        UE_LOGF(LogMetal, Error, "Metal Validation failures for vertex shader:\n%ls", Pipeline->VertexSource ? *NSStringToFString(Pipeline->VertexSource) : TEXT("nullptr"));
    }
    
    bOK = ValidateFunctionBindings(GetPipelineState(), EMetalShaderFragment, GraphicsPSO->PixelShader ? GraphicsPSO->PixelShader->SideTableBinding : -1);
    if (!bOK)
    {
        UE_LOGF(LogMetal, Error, "Metal Validation failures for fragment shader:\n%ls", Pipeline->FragmentSource ? *NSStringToFString(Pipeline->FragmentSource) : TEXT("nullptr"));
    }
#endif
}

template<typename TEnc>
void FMetalStateCache::SetRenderPipelineState(TEnc* CommandEncoder)
{
	SCOPE_CYCLE_COUNTER(STAT_MetalSetRenderPipelineStateTime);
	
    if ((PipelineBits & EMetalPipelineFlagRasterMask) != 0)
    {
    	FMetalShaderPipeline* Pipeline = GetPipelineState();

		check(Pipeline);
        CommandEncoder->SetRenderPipelineState(Pipeline);
        
#if METAL_USE_METAL_SHADER_CONVERTER
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		
		if(IsMetalBindlessEnabled())
		{
#if PLATFORM_SUPPORTS_MESH_SHADERS
			if (GraphicsPSO->VertexDeclaration != nullptr)
#endif // PLATFORM_SUPPORTS_MESH_SHADERS
			{
				// Update the stride table for Vertex input (done only once as this is constant/per pipeline).
				uint32* InputSlotStrides = GraphicsPSO->VertexDeclaration->InputDescriptorBufferStrides.GetData();
				for (uint32 i = 0; i < MaxVertexElementCount; i++)
				{
					VertexBufferVAs[i].stride = InputSlotStrides[i];
				}
			}
		}
#endif

        PipelineBits &= EMetalPipelineFlagComputeMask;
    }
	
	
#if METAL_DEBUG_OPTIONS
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
	if(!IsMetalBindlessEnabled())
#endif
	{
		Validate();
		
		if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
		{
			FMetalShaderPipeline* Pipeline = GetPipelineState();
			EMetalShaderStages VertexStage = EMetalShaderStages::Vertex;
			
			FMetalShaderResourceMask VertexMask = Pipeline->ResourceMask[EMetalShaderVertex];
			TArray<uint32>& MinVertexBufferSizes = Pipeline->BufferDataSizes[EMetalShaderVertex];
			const TMap<uint8, uint8>& VertexTexTypes = Pipeline->TextureTypes[EMetalShaderVertex];
			while(VertexMask.BufferMask)
			{
				uint32 Index = __builtin_ctz(VertexMask.BufferMask);
				VertexMask.BufferMask &= ~(1 << Index);
				
				if (VertexStage == EMetalShaderStages::Vertex)
				{
					FMetalBufferBinding const& Binding = ShaderBuffers[VertexStage].Buffers[Index];
					ensure(Binding.Buffer || Binding.Bytes);
					ensure(MinVertexBufferSizes.Num() > Index);
					ensure(Binding.Length >= MinVertexBufferSizes[Index]);
				}
			}
#if PLATFORM_MAC
			{
				uint64 LoTextures = (uint64)VertexMask.TextureMask;
				while(LoTextures)
				{
					uint32 Index = __builtin_ctzll(LoTextures);
					LoTextures &= ~(uint64(1) << uint64(Index));
					EnsureTextureAndType(VertexStage, Index, VertexTexTypes);
				}
				
				uint64 HiTextures = (uint64)(VertexMask.TextureMask >> FMetalTextureMask(64));
				while(HiTextures)
				{
					uint32 Index = __builtin_ctzll(HiTextures);
					HiTextures &= ~(uint64(1) << uint64(Index));
					EnsureTextureAndType(VertexStage, Index + 64, VertexTexTypes);
				}
			}
#else
			while(VertexMask.TextureMask)
			{
				uint32 Index = __builtin_ctz(VertexMask.TextureMask);
				VertexMask.TextureMask &= ~(1 << Index);
				
				EnsureTextureAndType(VertexStage, Index, VertexTexTypes);
			}
#endif
			while(VertexMask.SamplerMask)
			{
				uint32 Index = __builtin_ctz(VertexMask.SamplerMask);
				VertexMask.SamplerMask &= ~(1 << Index);
				ensure(ShaderSamplers[VertexStage].Samplers[Index]);
			}
			
			FMetalShaderResourceMask FragmentMask = Pipeline->ResourceMask[EMetalShaderFragment];
			TArray<uint32>& MinFragmentBufferSizes = Pipeline->BufferDataSizes[EMetalShaderFragment];
			const TMap<uint8, uint8>& FragmentTexTypes = Pipeline->TextureTypes[EMetalShaderFragment];
			while(FragmentMask.BufferMask)
			{
				uint32 Index = __builtin_ctz(FragmentMask.BufferMask);
				FragmentMask.BufferMask &= ~(1 << Index);
				
				FMetalBufferBinding const& Binding = ShaderBuffers[EMetalShaderStages::Pixel].Buffers[Index];
				ensure(Binding.Buffer || Binding.Bytes);
				ensure(MinFragmentBufferSizes.Num() > Index);
				ensure(Binding.Length >= MinFragmentBufferSizes[Index]);
			}
#if PLATFORM_MAC
			{
				uint64 LoTextures = (uint64)FragmentMask.TextureMask;
				while(LoTextures)
				{
					uint32 Index = __builtin_ctzll(LoTextures);
					LoTextures &= ~(uint64(1) << uint64(Index));
					EnsureTextureAndType(EMetalShaderStages::Pixel, Index, FragmentTexTypes);
				}
				
				uint64 HiTextures = (uint64)(FragmentMask.TextureMask >> FMetalTextureMask(64));
				while(HiTextures)
				{
					uint32 Index = __builtin_ctzll(HiTextures);
					HiTextures &= ~(uint64(1) << uint64(Index));
					EnsureTextureAndType(EMetalShaderStages::Pixel, Index + 64, FragmentTexTypes);
				}
			}
#else
			while(FragmentMask.TextureMask)
			{
				uint32 Index = __builtin_ctz(FragmentMask.TextureMask);
				FragmentMask.TextureMask &= ~(1 << Index);
				
				EnsureTextureAndType(EMetalShaderStages::Pixel, Index, FragmentTexTypes);
			}
#endif
			while(FragmentMask.SamplerMask)
			{
				uint32 Index = __builtin_ctz(FragmentMask.SamplerMask);
				FragmentMask.SamplerMask &= ~(1 << Index);
				ensure(ShaderSamplers[EMetalShaderStages::Pixel].Samplers[Index]);
			}
		}
	}
#endif // METAL_DEBUG_OPTIONS
}

template<typename TEnc>
void FMetalStateCache::SetComputePipelineState(TEnc* CommandEncoder)
{
	FMetalShaderPipelinePtr Pipeline;

	if ((PipelineBits & EMetalPipelineFlagComputeMask) != 0)
	{
		if(PreviousComputeShader != ComputeShader)
		{
			Pipeline = ComputeShader->GetPipeline(ComputeSpecConstants);
			check(Pipeline);
			CommandEncoder->SetComputePipelineState(Pipeline);

			PipelineBits &= EMetalPipelineFlagRasterMask;
			PreviousComputeShader = ComputeShader;
			PreviousComputePipeline = Pipeline;
		}
    }
	
	if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
	{
		if (!Pipeline)
		{
			Pipeline = PreviousComputePipeline;
		}
		check(Pipeline);
		
        FMetalShaderResourceMask ComputeMask = Pipeline->ResourceMask[EMetalShaderCompute];
		TArray<uint32>& MinComputeBufferSizes = Pipeline->BufferDataSizes[EMetalShaderCompute];
		const TMap<uint8, uint8>& ComputeTexTypes = Pipeline->TextureTypes[EMetalShaderCompute];
		while(ComputeMask.BufferMask)
		{
			uint32 Index = __builtin_ctz(ComputeMask.BufferMask);
			ComputeMask.BufferMask &= ~(1 << Index);
			
			FMetalBufferBinding const& Binding = ShaderBuffers[EMetalShaderStages::Compute].Buffers[Index];
			ensure(Binding.Buffer || Binding.Bytes);
			ensure(MinComputeBufferSizes.Num() > Index);
			ensure(Binding.Length >= MinComputeBufferSizes[Index]);
		}
#if PLATFORM_MAC
		{
			uint64 LoTextures = (uint64)ComputeMask.TextureMask;
			while(LoTextures)
			{
				uint32 Index = __builtin_ctzll(LoTextures);
				LoTextures &= ~(uint64(1) << uint64(Index));
				EnsureTextureAndType(EMetalShaderStages::Compute, Index, ComputeTexTypes);
			}
			
			uint64 HiTextures = (uint64)(ComputeMask.TextureMask >> FMetalTextureMask(64));
			while(HiTextures)
			{
				uint32 Index = __builtin_ctzll(HiTextures);
				HiTextures &= ~(uint64(1) << uint64(Index));
				EnsureTextureAndType(EMetalShaderStages::Compute, Index + 64, ComputeTexTypes);
			}
		}
#else
		while(ComputeMask.TextureMask)
		{
			uint32 Index = __builtin_ctz(ComputeMask.TextureMask);
			ComputeMask.TextureMask &= ~(1 << Index);
			
			EnsureTextureAndType(EMetalShaderStages::Compute, Index, ComputeTexTypes);
		}
#endif
		while(ComputeMask.SamplerMask)
		{
			uint32 Index = __builtin_ctz(ComputeMask.SamplerMask);
			ComputeMask.SamplerMask &= ~(1 << Index);
			ensure(ShaderSamplers[EMetalShaderStages::Compute].Samplers[Index]);
		}
	}
}

template<typename TEnc>
void FMetalStateCache::CommitResourceTable(EMetalShaderStages const Frequency, MTL::FunctionType const Type, TEnc* CommandEncoder)
{
	FMetalBufferBindings& BufferBindings = ShaderBuffers[Frequency];
	while(BufferBindings.Bound)
	{
		uint32 Index = __builtin_ctz(BufferBindings.Bound);
		BufferBindings.Bound &= ~(1 << Index);
		
		if (Index < ML_MaxBuffers)
		{
			FMetalBufferBinding& Binding = BufferBindings.Buffers[Index];
			if (Binding.Buffer)
			{
				CommandEncoder->SetShaderBuffer(Type, Binding.Buffer, Binding.Offset, Binding.Length, Index, Binding.Usage, BufferBindings.Formats[Index], Binding.ElementRowPitch, Binding.ReferencedResources);
			}
			else if (Binding.Bytes)
			{
				CommandEncoder->SetShaderData(Type, Binding.Bytes, Binding.Offset, Index, BufferBindings.Formats[Index], Binding.ElementRowPitch);
			}
#if METAL_RHI_RAYTRACING
			else if (Binding.AccelerationStructure)
			{
				CommandEncoder->SetShaderAccelerationStructure(Type, Binding.AccelerationStructure->GetAccelerationStructure(), Index);
			}
#endif // METAL_RHI_RAYTRACING
		}
	}
	
	FMetalTextureBindings& TextureBindings = ShaderTextures[Frequency];
#if PLATFORM_MAC
	uint64 LoTextures = (uint64)TextureBindings.Bound;
	while(LoTextures)
	{
		uint32 Index = __builtin_ctzll(LoTextures);
		LoTextures &= ~(uint64(1) << uint64(Index));
		
		if (Index < ML_MaxTextures && TextureBindings.Textures[Index])
		{
			CommandEncoder->SetShaderTexture(Type, TextureBindings.Textures[Index], Index, TextureBindings.Usage[Index]);
		}
	}
	
	uint64 HiTextures = (uint64)(TextureBindings.Bound >> FMetalTextureMask(64));
	while(HiTextures)
	{
		uint32 Index = __builtin_ctzll(HiTextures);
		HiTextures &= ~(uint64(1) << uint64(Index));
		Index += 64;
		
		if (Index < ML_MaxTextures && TextureBindings.Textures[Index])
		{
			CommandEncoder->SetShaderTexture(Type, TextureBindings.Textures[Index], Index, TextureBindings.Usage[Index]);
		}
	}
	
	TextureBindings.Bound = FMetalTextureMask(LoTextures) | (FMetalTextureMask(HiTextures) << FMetalTextureMask(64));
	check(TextureBindings.Bound == 0);
#else
	while(TextureBindings.Bound)
	{
		uint32 Index = __builtin_ctz(TextureBindings.Bound);
		TextureBindings.Bound &= ~(FMetalTextureMask(FMetalTextureMask(1) << FMetalTextureMask(Index)));
		
		if (Index < ML_MaxTextures && TextureBindings.Textures[Index])
		{
			CommandEncoder->SetShaderTexture(Type, TextureBindings.Textures[Index], Index, TextureBindings.Usage[Index]);
		}
	}
#endif
	
    FMetalSamplerBindings& SamplerBindings = ShaderSamplers[Frequency];
	while(SamplerBindings.Bound)
	{
		uint32 Index = __builtin_ctz(SamplerBindings.Bound);
		SamplerBindings.Bound &= ~(1 << Index);
		
		if (Index < ML_MaxSamplers && SamplerBindings.Samplers[Index])
		{
			CommandEncoder->SetShaderSamplerState(Type, SamplerBindings.Samplers[Index], Index);
		}
	}
}

void FMetalStateCache::ReleaseDescriptor(FMetalRenderPassDesc& Desc)
{
	GetUnifiedRenderPassDescriptorPool().ReleaseDescriptor(Device, Desc);
}

void FMetalStateCache::ClearPreviousComputeState()
{
	PreviousComputeShader.SafeRelease();
	PreviousComputePipeline.Reset();
}

#define METAL_INSTANTIATE_STATECACHE(TEnc) \
	template void FMetalStateCache::SetRenderState<TEnc>(TEnc*); \
	template void FMetalStateCache::SetRenderStoreActions<TEnc>(TEnc*); \
	template void FMetalStateCache::SetRenderPipelineState<TEnc>(TEnc*); \
	template void FMetalStateCache::SetComputePipelineState<TEnc>(TEnc*); \
	template void FMetalStateCache::CommitRenderResources<TEnc>(TEnc*, RHIValidation::FTracker*); \
	template void FMetalStateCache::CommitComputeResources<TEnc>(TEnc*, RHIValidation::FTracker*); \
	template void FMetalStateCache::CommitResourceTable<TEnc>(EMetalShaderStages const, MTL::FunctionType const, TEnc*);

METAL_INSTANTIATE_STATECACHE(FMetal3CommandEncoder)
METAL_INSTANTIATE_STATECACHE(FMetal4CommandEncoder)
#undef METAL_INSTANTIATE_STATECACHE

#if METAL_USE_METAL_SHADER_CONVERTER
template FMetalTransientAllocation FMetalStateCache::BuildComputeTopLevelArgumentBuffer<FMetal4CommandEncoder>(FMetal4CommandEncoder*, RHIValidation::FTracker*);
template void FMetalStateCache::IRMapVertexBuffers<FMetal3CommandEncoder>(FMetal3CommandEncoder*, bool);
template void FMetalStateCache::IRMapVertexBuffers<FMetal4CommandEncoder>(FMetal4CommandEncoder*, bool);
template void FMetalStateCache::FlushUsedResources<EMetalShaderStages::Compute, MTL::FunctionTypeKernel, FMetal3CommandEncoder>(FMetal3CommandEncoder*);
template void FMetalStateCache::FlushUsedResources<EMetalShaderStages::Compute, MTL::FunctionTypeKernel, FMetal4CommandEncoder>(FMetal4CommandEncoder*);
#endif

