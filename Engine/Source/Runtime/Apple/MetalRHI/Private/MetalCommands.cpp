// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCommands.cpp: Metal RHI commands implementation.
=============================================================================*/

#include "MetalRHIPrivate.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalShaderTypes.h"
#include "MetalGraphicsPipelineState.h"
#include "MetalVertexDeclaration.h"
#include "MetalRHIContext.h"
#include "MetalRHICommandContextT.h"
#include "MetalCommandTrace.h"
#include "GlobalShader.h"
#include "OneColorShader.h"
#include "RHICommandList.h"
#include "RHIStaticStates.h"
#include "ShaderParameterUtils.h"
#include "MetalProfiler.h"
#include "MetalCommandBuffer.h"
#include "StaticBoundShaderState.h"
#include "PipelineStateCache.h"
#include "RHICoreShader.h"
#include "RHIShaderParametersShared.h"
#include "RHIUtilities.h"
#include "MetalBindlessDescriptors.h"
#include "MetalDescriptorRange.h"
#include "MetalResourceCollection.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RHIUniformBufferUtilities.h"
#include "MetalDevice.h"
#include "HAL/IConsoleManager.h"

static const bool GUsesInvertedZ = true;

/** Vertex declaration for just one FVector4 position. */
class FVector4VertexDeclaration : public FRenderResource
{
public:
	FVertexDeclarationRHIRef VertexDeclarationRHI;
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		FVertexDeclarationElementList Elements;
		Elements.Add(FVertexElement(0, 0, VET_Float4, 0, sizeof(FVector4f)));
		VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
	}
	virtual void ReleaseRHI() override
	{
		VertexDeclarationRHI.SafeRelease();
	}
};
static TGlobalResource<FVector4VertexDeclaration> FVector4VertexDeclaration;

MTL::PrimitiveType TranslatePrimitiveType(uint32 PrimitiveType)
{
	switch (PrimitiveType)
	{
		case PT_TriangleList:	return MTL::PrimitiveTypeTriangle;
		case PT_TriangleStrip:	return MTL::PrimitiveTypeTriangleStrip;
		case PT_LineList:		return MTL::PrimitiveTypeLine;
		case PT_PointList:		return MTL::PrimitiveTypePoint;
		default:
			METAL_FATAL_ERROR("Unsupported primitive type %d", (int32)PrimitiveType);
			return MTL::PrimitiveTypeTriangle;
	}
}

static FORCEINLINE EMetalShaderStages GetShaderStage(EShaderFrequency ShaderFrequency)
{
	EMetalShaderStages Stage = EMetalShaderStages::Num;
	switch (ShaderFrequency)
	{
	case SF_Vertex:		Stage = EMetalShaderStages::Vertex; break;
	case SF_Pixel:		Stage = EMetalShaderStages::Pixel; break;
	case SF_Compute:	Stage = EMetalShaderStages::Compute; break;
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
	case SF_Geometry:   Stage = EMetalShaderStages::Geometry; break;
#endif
#if PLATFORM_SUPPORTS_MESH_SHADERS
	case SF_Mesh:               Stage = EMetalShaderStages::Mesh; break;
	case SF_Amplification:      Stage = EMetalShaderStages::Amplification; break;
#endif
	default:
		checkf(0, TEXT("FRHIShader Type %d is invalid or unsupported!"), (int32)ShaderFrequency);
		NOT_SUPPORTED("RHIShaderStage");
		break;
	}

	return Stage;
}

static FORCEINLINE EMetalShaderStages GetShaderStage(FRHIGraphicsShader* ShaderRHI)
{
	EMetalShaderStages Stage = EMetalShaderStages::Num;
	return GetShaderStage(ShaderRHI->GetFrequency());
}

void FMetalRHICommandContext::RHISetStreamSource(uint32 StreamIndex, FRHIBuffer* VertexBufferRHI,uint32 Offset)
{
    MTL_SCOPED_AUTORELEASE_POOL;;

    FMetalRHIBuffer* VertexBuffer = ResourceCast(VertexBufferRHI);

    static const FMetalBufferPtr NullBuffer;
    const FMetalBufferPtr& TheBuffer = VertexBuffer ? VertexBuffer->GetCurrentBuffer() : NullBuffer;

    StateCache.SetVertexStream(StreamIndex, TheBuffer, nullptr, Offset, VertexBuffer ? VertexBuffer->GetSize() : 0);
}

static void SetUniformBufferInternal(FMetalStateCache& StateCache, FMetalShaderData* ShaderData, EMetalShaderStages Stage, uint32 BufferIndex, FRHIUniformBuffer* UBRHI)
{
    StateCache.BindUniformBuffer(Stage, BufferIndex, UBRHI);

    FMetalShaderBindings& Bindings = ShaderData->Bindings;
    if ((Bindings.ConstantBuffers) & (1 << BufferIndex))
    {
        FMetalUniformBuffer* UB = ResourceCast(UBRHI);
#if METAL_USE_METAL_SHADER_CONVERTER
        if (IsMetalBindlessEnabled())
        {
            StateCache.IRBindUniformBuffer(Stage, BufferIndex, UB);
        }
        else
#endif
        {
            StateCache.SetShaderBuffer(Stage, UB->BackingBuffer, nullptr,
									   0, UB->GetSize(),
									   BufferIndex, MTL::ResourceUsageRead);
        }
    }
}

inline FMetalShaderData* GetShaderData(FRHIShader* InShaderRHI, EMetalShaderStages Stage)
{
    switch (Stage)
    {
    case EMetalShaderStages::Vertex:        return ResourceCast(static_cast<FRHIVertexShader*>(InShaderRHI));
#if PLATFORM_SUPPORTS_MESH_SHADERS
    case EMetalShaderStages::Mesh:          return ResourceCast(static_cast<FRHIMeshShader*>(InShaderRHI));
    case EMetalShaderStages::Amplification: return ResourceCast(static_cast<FRHIAmplificationShader*>(InShaderRHI));
#endif
    case EMetalShaderStages::Pixel:         return ResourceCast(static_cast<FRHIPixelShader*>(InShaderRHI));
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    case EMetalShaderStages::Geometry:      return ResourceCast(static_cast<FRHIGeometryShader*>(InShaderRHI));
#endif
    case EMetalShaderStages::Compute:       return ResourceCast(static_cast<FRHIComputeShader*>(InShaderRHI));
            
    default:
        checkf(0, TEXT("FRHIShader Type %d is invalid or unsupported!"), (int32)InShaderRHI->GetFrequency());
        NOT_SUPPORTED("RHIShaderStage");
    }
    return nullptr;
}

static void BindUniformBuffer(FMetalStateCache& StateCache, FRHIShader* Shader, EMetalShaderStages Stage, uint32 BufferIndex, FRHIUniformBuffer* InBuffer)
{
    if (FMetalShaderData* ShaderData = GetShaderData(Shader, Stage))
    {
        SetUniformBufferInternal(StateCache, ShaderData, Stage, BufferIndex, InBuffer);
    }
}

static void ApplyStaticUniformBuffersOnContext(FMetalRHICommandContext& Context,
											   FMetalStateCache& StateCache,
											   FRHIShader* Shader,
											   FMetalShaderData* ShaderData)
{
    if (Shader)
    {
        MTL_SCOPED_AUTORELEASE_POOL;

        const EMetalShaderStages Stage = GetMetalShaderFrequency(Shader->GetFrequency());

        UE::RHICore::ApplyStaticUniformBuffers(
            Shader,
            Context.GetStaticUniformBuffers(),
            [&StateCache, ShaderData, Stage](int32 BufferIndex, FRHIUniformBuffer* Buffer)
            {
                SetUniformBufferInternal(StateCache, ShaderData, Stage, BufferIndex, ResourceCast(Buffer));
            }
        );
    }
}

template <typename TRHIShader>
static void ApplyStaticUniformBuffersOnContext(FMetalRHICommandContext& Context,
											   FMetalStateCache& StateCache,
											   TRefCountPtr<TRHIShader>& Shader)
{
    if (IsValidRef(Shader))
    {
        ApplyStaticUniformBuffersOnContext(Context, StateCache, Shader, static_cast<FMetalShaderData*>(Shader.GetReference()));
    }
}

void FMetalRHICommandContext::RHISetComputePipelineState(FRHIComputePipelineState* ComputePipelineState)
{
    MTL_SCOPED_AUTORELEASE_POOL;
	
	check(!bWithinRenderPass);
	
	PushDescriptorUpdates();
    
    FMetalComputeShader* ComputeShader = ResourceCast(ComputePipelineState->GetComputeShader());

	// Extract specialization constants from the Metal compute PSO
	FMetalComputePipelineState* MetalComputePSO = ResourceCast(ComputePipelineState);

	// cache this for Dispatch
	// sets this compute shader pipeline as the current (this resets all state, so we need to set all resources after calling this)
	StateCache.SetComputeShader(ComputeShader, MetalComputePSO->GetSpecializationConstants());

    ApplyStaticUniformBuffersOnContext(*this, StateCache, ComputeShader, static_cast<FMetalShaderData*>(ComputeShader));
}

#if METAL_USE_METAL_SHADER_CONVERTER

template<typename TEnc>
static void SetMeshAndObjectBytes(TEnc* CommandEncoder, const void* Bytes, NS::UInteger Length, NS::UInteger Index)
{
	CommandEncoder->SetShaderBytes(MTL::FunctionTypeMesh, (const uint8*)Bytes, Length, Index);
	CommandEncoder->SetShaderBytes(MTL::FunctionTypeObject, (const uint8*)Bytes, Length, Index);
}

template<typename TEnc>
static void EncodeDrawMeshThreadgroups(TEnc& Encoder, MTL::Size ThreadgroupsPerGrid, MTL::Size ThreadsPerObjectThreadgroup, MTL::Size ThreadsPerMeshThreadgroup)
{
	if constexpr (TEnc::bIsMetal4)
	{
		Encoder.DrawMeshThreadgroups(ThreadgroupsPerGrid, ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);
	}
	else
	{
		METAL_TRACE_CMD_SIMPLE(Encoder.GetCommandBuffer(), DrawMeshThreadgroups);
		Encoder.GetRenderCommandEncoder()->drawMeshThreadgroups(ThreadgroupsPerGrid, ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);
	}
}

template<typename TEnc>
static void EncodeDrawMeshThreadgroupsIndirect(TEnc& Encoder, const FMetalBufferPtr& IndirectBuffer, uint64 IndirectBufferOffset, MTL::Size ThreadsPerObjectThreadgroup, MTL::Size ThreadsPerMeshThreadgroup)
{
	if constexpr (TEnc::bIsMetal4)
	{
		Encoder.DrawMeshThreadgroupsIndirect(IndirectBuffer, IndirectBufferOffset, ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);
	}
	else
	{
		Encoder.UseResource(IndirectBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);
		METAL_TRACE_CMD_SIMPLE(Encoder.GetCommandBuffer(), DrawMeshThreadgroupsIndirect);
		// The backing buffer can be a sub-allocation of the MTLBuffer.
		Encoder.GetRenderCommandEncoder()->drawMeshThreadgroups(IndirectBuffer->GetMTLBuffer(), IndirectBuffer->GetOffset() + IndirectBufferOffset,
																ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);
	}
}

#if PLATFORM_SUPPORTS_MESH_SHADERS

template<typename TEnc>
static void IRBindIndirectMeshDrawArguments(TEnc* CommandEncoder, MTL::PrimitiveType PrimitiveType, const FMetalBufferPtr& TheBackingBuffer, const uint32 ArgumentOffset, FMetalStateCache& State)
{
	IRRuntimeDrawInfo DrawInfos = { 0 };
	DrawInfos.primitiveTopology = static_cast<uint8_t>(PrimitiveType);

	CommandEncoder->UseResource(TheBackingBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);

	// Offsets passed to SetShaderBuffer are relative to the FMetalBuffer, the encoders add its sub-allocation offset.
	const NS::UInteger ArgumentsLength = TheBackingBuffer->GetLength() - ArgumentOffset;
	CommandEncoder->SetShaderBuffer(MTL::FunctionTypeMesh, TheBackingBuffer, ArgumentOffset, ArgumentsLength, kIRArgumentBufferDrawArgumentsBindPoint, MTL::ResourceUsageRead);
	CommandEncoder->SetShaderBuffer(MTL::FunctionTypeObject, TheBackingBuffer, ArgumentOffset, ArgumentsLength, kIRArgumentBufferDrawArgumentsBindPoint, MTL::ResourceUsageRead);
	SetMeshAndObjectBytes(CommandEncoder, &DrawInfos, sizeof(IRRuntimeDrawInfo), kIRArgumentBufferUniformsBindPoint);

	State.IRMapVertexBuffers(CommandEncoder, true);
}

template<typename TEnc>
static void IRBindDirectMeshDrawArguments(TEnc* CommandEncoder, MTL::PrimitiveType PrimitiveType, uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ, FMetalStateCache& State)
{
	IRRuntimeDrawInfo DrawInfos = { 0 };
	DrawInfos.primitiveTopology = static_cast<uint8_t>(PrimitiveType);

	// Same layout as the indirect argument buffer (FRHIDispatchIndirectParametersNoPadding).
	const uint32 DrawArguments[3] = { ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ };

	SetMeshAndObjectBytes(CommandEncoder, DrawArguments, sizeof(DrawArguments), kIRArgumentBufferDrawArgumentsBindPoint);
	SetMeshAndObjectBytes(CommandEncoder, &DrawInfos, sizeof(IRRuntimeDrawInfo), kIRArgumentBufferUniformsBindPoint);

	State.IRMapVertexBuffers(CommandEncoder, true);
}

/** Threadgroup sizes for drawMeshThreadgroups, taken from the bound shaders' [numthreads]. Without an amplification shader the object size is unused. */
static void GetMeshThreadgroupSizes(const FMetalStateCache& State, MTL::Size& OutThreadsPerObjectThreadgroup, MTL::Size& OutThreadsPerMeshThreadgroup)
{
	const FMetalGraphicsPipelineState* PipelineState = State.GetGraphicsPSO();
	check(PipelineState && PipelineState->MeshShader);

	OutThreadsPerMeshThreadgroup = PipelineState->MeshShader->GetThreadsPerThreadgroup();
	OutThreadsPerObjectThreadgroup = PipelineState->AmplificationShader ? PipelineState->AmplificationShader->GetThreadsPerThreadgroup() : MTL::Size::Make(1, 1, 1);
}

#endif

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
/** Index buffer for an emulated indexed draw; IndexBuffer is null for non-indexed draws. */
struct FMetalGeometryEmulationIndexBuffer
{
	FMetalBufferPtr IndexBuffer;
	MTL::IndexType IndexType = MTL::IndexTypeUInt16;
};

/**
 * Issues a direct draw through Metal Shader Converter's geometry shader emulation (vertex shader as object stage, geometry shader as
 * mesh stage). Mirrors IRRuntimeDrawPrimitivesGeometryEmulation / IRRuntimeDrawIndexedPrimitivesGeometryEmulation, but binds through
 * the encoder's stage-aware API so it also works on Metal 4. The caller must have called PrepareToRender and FlushBarriers.
 * @param StartVertexOrIndex start vertex for non-indexed draws, start index for indexed draws.
 */
template<typename TEnc>
static void DrawGeometryShaderEmulation(TEnc& Encoder, FMetalStateCache& StateCache, EPrimitiveType PrimitiveType, const FMetalGeometryEmulationIndexBuffer& Index,
	uint32 VertexOrIndexCount, uint32 NumInstances, uint32 FirstInstance, uint32 StartVertexOrIndex, int32 BaseVertex)
{
	const FMetalGraphicsPipelineState* PipelineState = StateCache.GetGraphicsPSO();
	const FMetalVertexShader* VertexShader = PipelineState->VertexShader.GetReference();
	const FMetalGeometryShader* GeometryShader = PipelineState->GeometryShader.GetReference();
	check(VertexShader && GeometryShader);

	// Both feed integer divisions in the MSC runtime helpers; zero means a stale or mismatched shader header.
	checkf(VertexShader->Bindings.OutputSizeVS > 0 && GeometryShader->Bindings.MaxInputPrimitivesPerMeshThreadgroupGS > 0,
		TEXT("Geometry shader emulation reflection missing (OutputSizeVS=%u, MaxInputPrimitivesPerMeshThreadgroupGS=%u)"),
		VertexShader->Bindings.OutputSizeVS, GeometryShader->Bindings.MaxInputPrimitivesPerMeshThreadgroupGS);

	const IRRuntimePrimitiveType IRPrimitiveType = (IRRuntimePrimitiveType)TranslatePrimitiveType(PrimitiveType);
	const bool bIndexed = Index.IndexBuffer.IsValid();

	// The last argument becomes DrawInfo.gsInstanceCount, the geometry shader's [instance(N)] count. Apple's reference draw helpers pass the
	// draw's instance count here, which re-runs every primitive once per draw instance (draw instances are already the grid height).
	IRRuntimeDrawInfo DrawInfo = IRRuntimeCalculateDrawInfoForGSEmulation(IRPrimitiveType,
		bIndexed ? (indextype_t)Index.IndexType : (indextype_t)-1,
		VertexShader->Bindings.OutputSizeVS,
		GeometryShader->Bindings.MaxInputPrimitivesPerMeshThreadgroupGS,
		GeometryShader->Bindings.InstanceCountGS);

	IRRuntimeDrawParams DrawParams = {};
	if (bIndexed)
	{
		// Indices are read by address; the start index travels in the draw arguments.
		DrawInfo.indexBuffer = Index.IndexBuffer->GetGPUAddress();
		Encoder.UseResource(Index.IndexBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);

		DrawParams.drawIndexed.indexCountPerInstance = VertexOrIndexCount;
		DrawParams.drawIndexed.instanceCount = NumInstances;
		DrawParams.drawIndexed.startIndexLocation = StartVertexOrIndex;
		DrawParams.drawIndexed.baseVertexLocation = BaseVertex;
		DrawParams.drawIndexed.startInstanceLocation = FirstInstance;
	}
	else
	{
		// kIRNonIndexedDraw (0); the symbol is only defined in the IR runtime's private implementation unit.
		DrawInfo.indexType = 0;

		DrawParams.draw.vertexCountPerInstance = VertexOrIndexCount;
		DrawParams.draw.instanceCount = NumInstances;
		DrawParams.draw.startVertexLocation = StartVertexOrIndex;
		DrawParams.draw.startInstanceLocation = FirstInstance;
	}

	const mtlsize_t ObjectThreadgroupCount = IRRuntimeCalculateObjectTgCountForTessellationAndGeometryEmulation(VertexOrIndexCount,
		DrawInfo.objectThreadgroupVertexStride, IRPrimitiveType, NumInstances);

	uint32_t ObjectThreadgroupSize = 0;
	uint32_t MeshThreadgroupSize = 0;
	IRRuntimeCalculateThreadgroupSizeForGeometry(IRPrimitiveType, GeometryShader->Bindings.MaxInputPrimitivesPerMeshThreadgroupGS,
		DrawInfo.objectThreadgroupVertexStride, &ObjectThreadgroupSize, &MeshThreadgroupSize);

	SetMeshAndObjectBytes(&Encoder, &DrawParams, sizeof(IRRuntimeDrawParams), kIRArgumentBufferDrawArgumentsBindPoint);
	SetMeshAndObjectBytes(&Encoder, &DrawInfo, sizeof(IRRuntimeDrawInfo), kIRArgumentBufferUniformsBindPoint);
	StateCache.IRMapVertexBuffers(&Encoder, true);

	EncodeDrawMeshThreadgroups(Encoder, MTL::Size::Make(ObjectThreadgroupCount.width, ObjectThreadgroupCount.height, ObjectThreadgroupCount.depth),
		MTL::Size::Make(ObjectThreadgroupSize, 1, 1), MTL::Size::Make(MeshThreadgroupSize, 1, 1));
}

/**
 * Indirect draws can't go through geometry shader emulation: sizing the object threadgroup grid needs the draw's vertex count on the CPU.
 * Returns true (and reports once) when a geometry shader is bound, so the caller skips the draw instead of issuing a vertex draw on a mesh pipeline.
 */
static bool IsUnsupportedIndirectGeometryShaderDraw(const FMetalStateCache& StateCache)
{
	if (IsValidRef(StateCache.GetGraphicsPSO()->GeometryShader))
	{
		ensureMsgf(false, TEXT("Metal: indirect draws with a geometry shader bound are not supported; the draw is skipped."));
		return true;
	}
	return false;
}
#endif // PLATFORM_SUPPORTS_GEOMETRY_SHADERS
#endif

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDispatchComputeShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ)
{
	RHI_DISPATCH_CALL_INC();

    MTL_SCOPED_AUTORELEASE_POOL;

	ThreadGroupCountX = FMath::Max(ThreadGroupCountX, 1u);
	ThreadGroupCountY = FMath::Max(ThreadGroupCountY, 1u);
	ThreadGroupCountZ = FMath::Max(ThreadGroupCountZ, 1u);

	BeginComputeEncoder();
	check(Encoder.GetCommandBuffer());
	check(Encoder.IsComputeCommandEncoderActive());

	PrepareToDispatch();

	// Flush any pending barriers before dispatch (Metal 4 only, no-op for Metal 3)
	Encoder.FlushBarriers();

	// Bind shader resources
	if(!IsMetalBindlessEnabled())
	{
		StateCache.CommitResourceTable(EMetalShaderStages::Compute, MTL::FunctionTypeKernel, &Encoder);

		FMetalComputeShader const* ComputeShader = StateCache.GetComputeShader();
		if (ComputeShader->SideTableBinding >= 0)
		{
			Encoder.SetShaderSideTable(MTL::FunctionTypeKernel, ComputeShader->SideTableBinding);
			StateCache.SetShaderBuffer(EMetalShaderStages::Compute, nullptr, nullptr, 0, 0, ComputeShader->SideTableBinding, MTL::ResourceUsage(0));
		}
	}

	StateCache.SetComputePipelineState(&Encoder);

	TRefCountPtr<FMetalComputeShader> ComputeShader = StateCache.GetComputeShader();
	check(ComputeShader);

	MTL::Size ThreadgroupCounts = MTL::Size(ComputeShader->NumThreadsX, ComputeShader->NumThreadsY, ComputeShader->NumThreadsZ);
	check(ComputeShader->NumThreadsX > 0 && ComputeShader->NumThreadsY > 0 && ComputeShader->NumThreadsZ > 0);
	MTL::Size Threadgroups = MTL::Size(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);

	Encoder.CommitArgumentTables();

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// Per-dispatch debug group so a reused compute encoder shows one named scope per dispatch in captures.
	Encoder.PushDebugGroup(ComputeShader->GetDebugLabelNS());
#endif

	METAL_TRACE_DISPATCH(Encoder.GetCommandBuffer(), DispatchThreadgroups, ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);
	Encoder.GetComputeCommandEncoder()->dispatchThreadgroups(Threadgroups, ThreadgroupCounts);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	Encoder.PopDebugGroup();
#endif

	EndComputeEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDispatchIndirectComputeShader(FRHIBuffer* ArgumentBufferRHI, uint32 ArgumentOffset)
{
	RHI_DISPATCH_CALL_INC();

    MTL_SCOPED_AUTORELEASE_POOL;

	if (Device.SupportsFeature(EMetalFeaturesIndirectBuffer))
	{
		FMetalRHIBuffer* VertexBuffer = ResourceCast(ArgumentBufferRHI);

		check(VertexBuffer);
		{
			BeginComputeEncoder();

			check(Encoder.GetCommandBuffer());
			check(Encoder.IsComputeCommandEncoderActive());

			PrepareToDispatch();

			Encoder.FlushBarriers();

			// Bind shader resources
			if(!IsMetalBindlessEnabled())
			{
				StateCache.CommitResourceTable(EMetalShaderStages::Compute, MTL::FunctionTypeKernel, &Encoder);

				FMetalComputeShader const* ComputeShader = StateCache.GetComputeShader();
				if (ComputeShader->SideTableBinding >= 0)
				{
					Encoder.SetShaderSideTable(MTL::FunctionTypeKernel, ComputeShader->SideTableBinding);
					StateCache.SetShaderBuffer(EMetalShaderStages::Compute, nullptr, nullptr, 0, 0, ComputeShader->SideTableBinding, MTL::ResourceUsage(0));
				}
			}

			StateCache.SetComputePipelineState(&Encoder);
			
			TRefCountPtr<FMetalComputeShader> ComputeShader = StateCache.GetComputeShader();
			check(ComputeShader);

			MTL::Size ThreadgroupCounts = MTL::Size(ComputeShader->NumThreadsX, ComputeShader->NumThreadsY, ComputeShader->NumThreadsZ);
			check(ComputeShader->NumThreadsX > 0 && ComputeShader->NumThreadsY > 0 && ComputeShader->NumThreadsZ > 0);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
			Encoder.PushDebugGroup(ComputeShader->GetDebugLabelNS());
#endif

			if constexpr (TEnc::bIsMetal4)
			{
				MTL4::ComputeCommandEncoder* MTL4Encoder = reinterpret_cast<MTL4::ComputeCommandEncoder*>(Encoder.GetComputeCommandEncoder());

				Encoder.CommitArgumentTables();

				METAL_TRACE_CMD_SIMPLE(Encoder.GetCommandBuffer(), DispatchThreadgroupsIndirect);
				MTL4Encoder->dispatchThreadgroups(VertexBuffer->GetCurrentBuffer()->GetGPUAddress() + ArgumentOffset, ThreadgroupCounts);
			}
			else
			{
				METAL_TRACE_CMD_SIMPLE(Encoder.GetCommandBuffer(), DispatchThreadgroupsIndirect);
				Encoder.GetComputeCommandEncoder()->dispatchThreadgroups(VertexBuffer->GetCurrentBuffer()->GetMTLBuffer(),
																				 VertexBuffer->GetCurrentBuffer()->GetOffset() + ArgumentOffset, ThreadgroupCounts);
			}

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
			Encoder.PopDebugGroup();
#endif

			EndComputeEncoder();
		}
	}
	else
	{
		NOT_SUPPORTED("RHIDispatchIndirectComputeShader");
	}
}

static TAutoConsoleVariable<bool> CVarMetalShaderBundlesAsyncPipelineVariants(
	TEXT("r.Metal.ShaderBundles.AsyncPipelineVariants"),
	true,
	TEXT("When r.Metal.ShaderBundles is 2: true (default) builds missing indirect command buffer pipeline variants on background\n")
	TEXT("tasks and runs those bundles through the per-record loop until they are ready; false compiles them on first use (tests)."),
	ECVF_RenderThreadSafe);

template<typename TEnc>
bool TMetalRHICommandContext<TEnc>::DispatchComputeShaderBundleNative(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches)
{
#if METAL_USE_METAL_SHADER_CONVERTER
	if constexpr (TEnc::bIsMetal4)
	{
		FMetalShaderBundleResources* BundleResources = Device.GetShaderBundleResources();
		if (!BundleResources || StateCache.GetOverriddenDescriptorHeap() != nullptr || (uint32)Dispatches.Num() > FMetalShaderBundleResources::GetMaxCommands())
		{
			return false;
		}

		// Records carry their per-record value in their own loose parameters; root constants would be dropped here.
		check(!GRHISupportsShaderRootConstants);

		TRACE_CPUPROFILER_EVENT_SCOPE(MetalDispatchComputeShaderBundleNative);
		MTL_SCOPED_AUTORELEASE_POOL;

		FMetalTempAllocator* Allocator = Device.GetUniformAllocator();
		const uint32 MaxEntries = Dispatches.Num();
		const FMetalTransientAllocation EntriesAllocation = Allocator->AllocateTransient(MaxEntries * sizeof(FMetalShaderBundleComputeEntry));
		const FMetalTransientAllocation PipelinesAllocation = Allocator->AllocateTransient(MaxEntries * sizeof(MTL::ResourceID));
		FMetalShaderBundleComputeEntry* Entries = reinterpret_cast<FMetalShaderBundleComputeEntry*>(EntriesAllocation.Contents);
		MTL::ResourceID* Pipelines = reinterpret_cast<MTL::ResourceID*>(PipelinesAllocation.Contents);

		ShaderBundlePipelineIndices.Reset();
		TArray<FMetalShaderPipelinePtr> BundlePipelines;
		uint32 NumEntries = 0;
		uint32 NumPipelines = 0;
		bool bAllPipelinesReady = true;
		const bool bAsyncPipelineVariants = CVarMetalShaderBundlesAsyncPipelineVariants.GetValueOnAnyThread();

		// Check everything that forces the per-record loop before any record is bound into this context. ICB pipeline
		// variants compile here on first use.
		for (const FRHIShaderBundleComputeDispatch& Dispatch : Dispatches)
		{
			if (!Dispatch.IsValid() || Dispatch.Shader == nullptr)
			{
				continue;
			}

			if (Dispatch.RHIPipeline == nullptr && Dispatch.PipelineState == nullptr)
			{
				return false;
			}

			FMetalComputeShader* ComputeShader = ResourceCast(Dispatch.Shader);
			uint32& PipelineIndex = ShaderBundlePipelineIndices.FindOrAdd(ComputeShader, MAX_uint32);
			if (PipelineIndex == MAX_uint32)
			{
				// A missing variant sends the bundle to the loop; keep scanning so every missing variant is requested
				// this frame, not one per frame.
				FMetalShaderPipelinePtr Pipeline = bAsyncPipelineVariants ? ComputeShader->GetIndirectCommandBufferPipelineIfReady() : ComputeShader->GetIndirectCommandBufferPipeline();
				if (!Pipeline)
				{
					bAllPipelinesReady = false;
					continue;
				}
				Pipelines[NumPipelines] = Pipeline->ComputePipelineState->gpuResourceID();
				PipelineIndex = NumPipelines++;
				BundlePipelines.Add(MoveTemp(Pipeline));
			}
		}

		if (!bAllPipelinesReady)
		{
			return false;
		}

		// Bind each record through the regular binder, but bake its bindings into its own top-level argument buffer
		// instead of dispatching. Call this context directly: its state cache is read between calls, and a command list
		// may defer them.
		for (const FRHIShaderBundleComputeDispatch& Dispatch : Dispatches)
		{
			if (!Dispatch.IsValid() || Dispatch.Shader == nullptr)
			{
				continue;
			}

			checkf(Dispatch.Shader->HasShaderBundleUsage(), TEXT("All shaders in a bundle must specify CFLAG_ShaderBundle"));

			FRHIComputePipelineState* RHIPipeline = Dispatch.RHIPipeline ? Dispatch.RHIPipeline : ExecuteSetComputePipelineState(Dispatch.PipelineState);
			RHISetComputePipelineState(RHIPipeline);

			if (SharedBindlessParameters.Num())
			{
				RHISetShaderParameters(Dispatch.Shader, {}, {}, {}, SharedBindlessParameters);
			}

			if (Dispatch.Parameters->HasParameters())
			{
				RHISetShaderParameters(
					Dispatch.Shader,
					Dispatch.Parameters->ParametersData,
					Dispatch.Parameters->Parameters,
					Dispatch.Parameters->ResourceParameters,
					Dispatch.Parameters->BindlessParameters);
			}

			FMetalComputeShader* ComputeShader = ResourceCast(Dispatch.Shader);
			check(StateCache.GetComputeShader() == ComputeShader);

			// ICB pipelines are unspecialized. A record with specialization constants sends the whole bundle to the
			// per-record loop, which rebinds every record. Like every RHI's emulation, the loop sets the unspecialized
			// pipeline of Dispatch.Shader.
			if (!StateCache.GetComputeSpecConstants().IsEmpty())
			{
				return false;
			}

			FMetalShaderBundleComputeEntry& Entry = Entries[NumEntries++];
#if ENABLE_RHI_VALIDATION
			Entry.TopLevelArgumentBuffer = StateCache.BuildComputeTopLevelArgumentBuffer(&Encoder, Tracker).GPUAddress;
			if (Tracker)
			{
				// Drop this record's uniform buffer UAVs so they don't carry into the next record's checks.
				Tracker->ResetUAVState(RHIValidation::EUAVMode::Compute);
			}
#else
			Entry.TopLevelArgumentBuffer = StateCache.BuildComputeTopLevelArgumentBuffer(&Encoder, nullptr).GPUAddress;
#endif
			Entry.PipelineIndex = ShaderBundlePipelineIndices.FindChecked(ComputeShader);
			Entry.RecordIndex = Dispatch.RecordIndex;
			Entry.ThreadsPerThreadgroupX = ComputeShader->NumThreadsX;
			Entry.ThreadsPerThreadgroupY = ComputeShader->NumThreadsY;
			Entry.ThreadsPerThreadgroupZ = ComputeShader->NumThreadsZ;
			Entry.Padding = 0;
		}

		if (NumEntries == 0)
		{
			return true;
		}

		const FMetalTransientAllocation RangeAllocation = Allocator->AllocateTransient(sizeof(MTL::IndirectCommandBufferExecutionRange));
		MTL::IndirectCommandBufferExecutionRange* ExecutionRange = reinterpret_cast<MTL::IndirectCommandBufferExecutionRange*>(RangeAllocation.Contents);
		ExecutionRange->location = 0;
		ExecutionRange->length = 0;

		MTL::IndirectCommandBuffer* IndirectCommandBuffer = BundleResources->AcquireCommandBuffer(NumEntries);
		if (!IndirectCommandBuffer)
		{
			// As with specialization constants, the per-record loop rebinds every record.
			return false;
		}

		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		FMetalRHIBuffer* ArgBuffer = ResourceCast(RecordArgBuffer);

		FMetalShaderBundleEncodeParams EncodeParams;
		EncodeParams.CommandBuffer = IndirectCommandBuffer->gpuResourceID();
		EncodeParams.Entries = EntriesAllocation.GPUAddress;
		EncodeParams.Pipelines = PipelinesAllocation.GPUAddress;
		EncodeParams.ExecutionRange = RangeAllocation.GPUAddress;
		EncodeParams.RecordArgBuffer = ArgBuffer->GetCurrentBuffer()->GetGPUAddress();
		EncodeParams.ResourceHeap = BindlessDescriptorManager->GetStandardResourceHeap()->GetCurrentBuffer()->GetGPUAddress();
		EncodeParams.SamplerHeap = BindlessDescriptorManager->GetSamplerResourceHeap()->GetCurrentBuffer()->GetGPUAddress();
		EncodeParams.NumEntries = NumEntries;
		EncodeParams.ArgOffset = ShaderBundle->ArgOffset;
		EncodeParams.ArgStride = ShaderBundle->ArgStride;

		BeginComputeEncoder();
		check(Encoder.IsComputeCommandEncoderActive());
		Encoder.FlushBarriers();

		MTL4::ComputeCommandEncoder* MTL4Encoder = reinterpret_cast<MTL4::ComputeCommandEncoder*>(Encoder.GetComputeCommandEncoder());
		check(MTL4Encoder);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		Encoder.PushDebugGroup(NS::String::string("ShaderBundleNative", NS::UTF8StringEncoding));
#endif

		Encoder.SetComputePipelineState(BundleResources->GetEncodePipeline());
		Encoder.SetShaderBytes(MTL::FunctionTypeKernel, reinterpret_cast<const uint8*>(&EncodeParams), sizeof(EncodeParams), 0);
		Encoder.CommitArgumentTables();

		RHI_DISPATCH_CALL_INC();
		METAL_TRACE_CMD_SIMPLE(Encoder.GetCommandBuffer(), DispatchThreadgroups);
		MTL4Encoder->dispatchThreadgroups(
			MTL::Size(FMath::DivideAndRoundUp(NumEntries, FMetalShaderBundleResources::EncodeThreadgroupSize), 1, 1),
			MTL::Size(FMetalShaderBundleResources::EncodeThreadgroupSize, 1, 1));

		// The encoded commands and the execution range must be visible before the commands run.
		MTL4Encoder->barrierAfterEncoderStages(MTL::StageDispatch, MTL::StageDispatch, MTL4::VisibilityOptionDevice);

		RHI_DISPATCH_CALL_INC();
		METAL_TRACE_CMD_SIMPLE(Encoder.GetCommandBuffer(), DispatchThreadgroupsIndirect);
		MTL4Encoder->executeCommandsInBuffer(IndirectCommandBuffer, RangeAllocation.GPUAddress);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		Encoder.PopDebugGroup();
#endif

		// Keep the encoder open so the following transition places its barrier on it, as for any dispatch. Executed
		// commands leave the pipeline and argument bindings undefined, so force a full rebind on the next dispatch.
		StateCache.ClearPreviousComputeState();
		StateCache.SetStateDirty();

		BundleResources->ReleaseCommandBufferOnCompletion(IndirectCommandBuffer, MoveTemp(BundlePipelines), *GetContextSyncPoint());
		return true;
	}
#endif

	return false;
}

void FMetalRHICommandContext::RHISetViewport(float MinX, float MinY,float MinZ, float MaxX, float MaxY,float MaxZ)
{
    MTL_SCOPED_AUTORELEASE_POOL;

	MTL::Viewport Viewport;
	Viewport.originX = MinX;
	Viewport.originY = MinY;
	Viewport.width = MaxX - MinX;
	Viewport.height = MaxY - MinY;
	Viewport.znear = MinZ;
	Viewport.zfar = MaxZ;
	
	StateCache.SetViewport(Viewport);
}

void FMetalRHICommandContext::RHISetStereoViewport(float LeftMinX, float RightMinX, float LeftMinY, float RightMinY, float MinZ, float LeftMaxX, float RightMaxX, float LeftMaxY, float RightMaxY, float MaxZ)
{
	if (Device.SupportsFeature(EMetalFeaturesMultipleViewports))
	{
        MTL_SCOPED_AUTORELEASE_POOL;
        
		MTL::Viewport Viewport[2];
		
		Viewport[0].originX = LeftMinX;
		Viewport[0].originY = LeftMinY;
		Viewport[0].width = LeftMaxX - LeftMinX;
		Viewport[0].height = LeftMaxY - LeftMinY;
		Viewport[0].znear = MinZ;
		Viewport[0].zfar = MaxZ;
		
		Viewport[1].originX = RightMinX;
		Viewport[1].originY = RightMinY;
		Viewport[1].width = RightMaxX - RightMinX;
		Viewport[1].height = RightMaxY - RightMinY;
		Viewport[1].znear = MinZ;
		Viewport[1].zfar = MaxZ;
		
		StateCache.SetViewports(Viewport, 2);
	}
	else
	{
		NOT_SUPPORTED("RHISetStereoViewport");
	}
}

void FMetalRHICommandContext::RHISetMultipleViewports(uint32 Count, const FViewportBounds* Data)
{ 
	NOT_SUPPORTED("RHISetMultipleViewports");
}

void FMetalRHICommandContext::RHISetScissorRect(bool bEnable,uint32 MinX,uint32 MinY,uint32 MaxX,uint32 MaxY)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
	MTL::ScissorRect Scissor;
	Scissor.x = MinX;
	Scissor.y = MinY;
	Scissor.width = MaxX - MinX;
	Scissor.height = MaxY - MinY;

	// metal doesn't support 0 sized scissor rect
	if (bEnable == false || Scissor.width == 0 || Scissor.height == 0)
	{
		MTL::Viewport const& Viewport = StateCache.GetViewport(0);
		CGSize FBSize = StateCache.GetFrameBufferSize();
		
		Scissor.x = Viewport.originX;
		Scissor.y = Viewport.originY;
		Scissor.width = (Viewport.originX + Viewport.width <= FBSize.width) ? Viewport.width : FBSize.width - Viewport.originX;
		Scissor.height = (Viewport.originY + Viewport.height <= FBSize.height) ? Viewport.height : FBSize.height - Viewport.originY;
	}
	StateCache.SetScissorRect(bEnable, Scissor);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHISetGraphicsPipelineState(FRHIGraphicsPipelineState* GraphicsState, uint32 StencilRef, bool bApplyAdditionalState)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
    FMetalGraphicsPipelineState* PipelineState = ResourceCast(GraphicsState);
    if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelResetOnBind && StateCache.GetGraphicsPSO() != PipelineState)
    {
		Encoder.ResetLive();
    }
	StateCache.SetGraphicsPipelineState(PipelineState);

    RHISetStencilRef(StencilRef);
    RHISetBlendFactor(FLinearColor(1.0f, 1.0f, 1.0f));

    if (bApplyAdditionalState)
    {
#if PLATFORM_SUPPORTS_MESH_SHADERS
        ApplyStaticUniformBuffersOnContext(*this, StateCache, PipelineState->MeshShader);
        ApplyStaticUniformBuffersOnContext(*this, StateCache, PipelineState->AmplificationShader);
#endif
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
        ApplyStaticUniformBuffersOnContext(*this, StateCache, PipelineState->GeometryShader);
#endif
        ApplyStaticUniformBuffersOnContext(*this, StateCache, PipelineState->VertexShader);
        ApplyStaticUniformBuffersOnContext(*this, StateCache, PipelineState->PixelShader);
    }
}

void FMetalRHICommandContext::RHISetStaticUniformBuffers(const FUniformBufferStaticBindings& InUniformBuffers)
{
	FMemory::Memzero(StaticUniformBuffers.GetData(), StaticUniformBuffers.Num() * sizeof(FRHIUniformBuffer*));

	if (const FRHIShaderBindingLayout* Layout = InUniformBuffers.GetShaderBindingLayout())
	{
		check(InUniformBuffers.GetUniformBufferCount() == Layout->GetNumUniformBufferEntries());

		for (int32 Index = 0; Index < InUniformBuffers.GetUniformBufferCount(); ++Index)
		{
			StaticUniformBuffers[Index] = InUniformBuffers.GetUniformBuffer(Index);
			checkf(StaticUniformBuffers[Index], TEXT("Static uniform buffer at index %d is referenced in the shader binding layout but is not provided"), Index);
		}

		ShaderBindingLayout = Layout;
	}
	else
	{
		for (int32 Index = 0; Index < InUniformBuffers.GetUniformBufferCount(); ++Index)
		{
			FUniformBufferStaticSlot Slot = InUniformBuffers.GetSlot(Index);
			StaticUniformBuffers[Slot] = InUniformBuffers.GetUniformBuffer(Index);
		}

		ShaderBindingLayout = nullptr;
	}
}

void FMetalRHICommandContext::RHISetStaticUniformBuffer(FUniformBufferStaticSlot InSlot, FRHIUniformBuffer* InBuffer)
{
	StaticUniformBuffers[InSlot] = InBuffer;
}

struct FMetalShaderBinder
{
	FMetalStateCache& StateCache;
	const EMetalShaderStages Stage;
	FMetalShaderParameterCache& ShaderParameters;
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	const bool bBindlessResources;
	const bool bBindlessSamplers;
#endif

	FMetalShaderBinder(FMetalStateCache& InStateCache, EShaderFrequency ShaderFrequency)
		: StateCache(InStateCache)
		, Stage(GetMetalShaderFrequency(ShaderFrequency))
		, ShaderParameters(StateCache.GetShaderParameters(Stage))
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		, bBindlessResources(IsMetalBindlessEnabled())
		, bBindlessSamplers(IsMetalBindlessEnabled())
#endif
	{
	}

	void SetParameter(uint32 BufferIndex, uint32 BaseIndex, uint32 NumBytes, const void* NewValue)
	{
		ShaderParameters.Set(BufferIndex, BaseIndex, NumBytes, NewValue);
	}

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	void SetBindlessHandle(const FRHIDescriptorHandle& Handle, uint32 Offset)
	{
		if (Handle.IsValid())
		{
			const uint32 BindlessIndex = Handle.GetIndex();
			ShaderParameters.Set(0, Offset, 4, &BindlessIndex);
		}
	}
#endif

	void SetUAV(FRHIUnorderedAccessView* InUnorderedAccessView, uint32 Index, bool bClearResources = false)
	{
		FMetalUnorderedAccessView* UAV = ResourceCast(InUnorderedAccessView);
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		if (bBindlessResources)
		{
			StateCache.IRMakeUAVResident(Stage, UAV);
		}
		else
#endif
		{
			StateCache.SetShaderUnorderedAccessView(Stage, Index, UAV);
		}
	}

	void SetSRV(FRHIShaderResourceView* InShaderResourceView, uint32 Index)
	{
		FMetalShaderResourceView* SRV = ResourceCast(InShaderResourceView);
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		if (bBindlessResources)
		{
			StateCache.IRMakeSRVResident(Stage, SRV);
		}
		else
#endif
		{
			StateCache.SetShaderResourceView(Stage, Index, SRV);
		}
	}

	void SetTexture(FRHITexture* InTexture, uint32 Index)
	{
		FMetalSurface* Surface = GetMetalSurfaceFromRHITexture(InTexture);
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		if (bBindlessResources)
		{
			StateCache.IRMakeTextureResident(Stage, Surface->Texture.get());
		}
		else
#endif
		{
			if (Surface)
			{
				if (Surface->Texture || !EnumHasAnyFlags(Surface->GetDesc().Flags, ETextureCreateFlags::Presentable))
				{
					StateCache.SetShaderTexture(Stage, Surface->Texture.get(), Index, (MTL::ResourceUsage)(MTL::ResourceUsageRead | MTL::ResourceUsageSample));
				}
				else
				{
					MTLTexturePtr Tex = Surface->GetCurrentTexture();
					StateCache.SetShaderTexture(Stage, Tex.get(), Index, (MTL::ResourceUsage)(MTL::ResourceUsageRead | MTL::ResourceUsageSample));
				}
			}
			else
			{
				StateCache.SetShaderTexture(Stage, nullptr, Index, MTL::ResourceUsage(0));
			}
		}
	}

	void SetSampler(FRHISamplerState* InSampler, uint32 Index)
	{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		if (bBindlessSamplers)
		{
		}
		else
#endif
		{
			FMetalSamplerState* Sampler = ResourceCast(InSampler);
			StateCache.SetShaderSamplerState(Stage, Sampler, Index);
		}
	}

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	void SetResourceCollection(FRHIResourceCollection* ResourceCollection, uint32 Index)
	{
		FMetalResourceCollection* MetalResourceCollection = ResourceCast(ResourceCollection);
		SetSRV(MetalResourceCollection->GetShaderResourceView(), Index);
	}

	void SetDescriptorRange(FRHIDescriptorRange* DescriptorRange, uint32 Index)
	{
		static_cast<FMetalDescriptorRange*>(DescriptorRange)->MakeResident(StateCache, Stage);
	}

	void SetDescriptorRangeParameter(FRHIDescriptorRange* DescriptorRange, uint32 Offset)
	{
		const FRHIDescriptorRangeShaderData ShaderData = DescriptorRange->GetShaderData();
		ShaderParameters.Set(0, Offset, sizeof(ShaderData), &ShaderData);

		SetDescriptorRange(DescriptorRange, Offset);
	}
#endif
};

FRHIDescriptorHandle GetDescriptorHandleFromTexture(FRHITexture* InTexture)
{
	if (FMetalSurface* Surface = GetMetalSurfaceFromRHITexture(InTexture))
	{
		FRHIDescriptorHandle Handle = Surface->GetDefaultBindlessHandle();
		if (Handle.IsValid())
		{
			return Handle;
		}

		if (Surface->Viewport)
		{
			// We need to update the drawable texture on the surface and create a bindless handle, we can ignore the return value.
			Surface->GetDrawableTexture();
			return Surface->GetDefaultBindlessHandle();
		}
	}

	return FRHIDescriptorHandle();
}

static void SetShaderParameters(
	FMetalStateCache& StateCache
	, FRHIShader* Shader
	, EShaderFrequency ShaderFrequency
	, TArrayView<const uint8> InParametersData
	, TArrayView<const FRHIShaderParameter> InParameters
	, TArrayView<const FRHIShaderParameterResource> InResourceParameters
	, TArrayView<const FRHIShaderParameterResource> InBindlessParameters)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	FMetalShaderBinder Binder(StateCache, ShaderFrequency);

	for (const FRHIShaderParameter& Parameter : InParameters)
	{
		Binder.SetParameter(Parameter.BufferIndex, Parameter.BaseIndex, Parameter.ByteSize, &InParametersData[Parameter.ByteOffset]);
	}

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	for (const FRHIShaderParameterResource& Parameter : InBindlessParameters)
	{
		if (FRHIResource* Resource = Parameter.Resource)
		{
			if (Parameter.Type == FRHIShaderParameterResource::EType::UniformBuffer)
			{
				UE::RHI::Private::SetAllUniformBufferResourcesForBindless(Binder, static_cast<FRHIUniformBuffer*>(Resource));
			}
			else if (Parameter.Type == FRHIShaderParameterResource::EType::DescriptorRange)
			{
				Binder.SetDescriptorRangeParameter(static_cast<FRHIDescriptorRange*>(Resource), Parameter.Index);
			}
			else
			{
				FRHIDescriptorHandle Handle;

				switch (Parameter.Type)
				{
				case FRHIShaderParameterResource::EType::Texture:
					Handle = GetDescriptorHandleFromTexture(static_cast<FRHITexture*>(Resource));
					Binder.SetTexture(static_cast<FRHITexture*>(Resource), Parameter.Index);
					break;
				case FRHIShaderParameterResource::EType::ResourceView:
					Handle = static_cast<FRHIShaderResourceView*>(Resource)->GetBindlessHandle();
					Binder.SetSRV(static_cast<FRHIShaderResourceView*>(Resource), Parameter.Index);
					break;
				case FRHIShaderParameterResource::EType::UnorderedAccessView:
					Handle = static_cast<FRHIUnorderedAccessView*>(Resource)->GetBindlessHandle();
					Binder.SetUAV(static_cast<FRHIUnorderedAccessView*>(Resource), Parameter.Index, true);
					break;
				case FRHIShaderParameterResource::EType::Sampler:
					Handle = static_cast<FRHISamplerState*>(Resource)->GetBindlessHandle();
					Binder.SetSampler(static_cast<FRHISamplerState*>(Resource), Parameter.Index);
					break;
				case FRHIShaderParameterResource::EType::ResourceCollection:
					Handle = static_cast<FRHIResourceCollection*>(Resource)->GetBindlessHandle();
					Binder.SetResourceCollection(static_cast<FRHIResourceCollection*>(Resource), Parameter.Index);
					break;
				}

				checkf(Handle.IsValid(), TEXT("Metal resource did not provide a valid descriptor handle. Please validate that all D3D12 types can provide this or that the resource is still valid."));
				Binder.SetBindlessHandle(Handle, Parameter.Index);
			}
		}
	}
#endif 

	for (const FRHIShaderParameterResource& Parameter : InResourceParameters)
	{
		if (Parameter.Type == FRHIShaderParameterResource::EType::UnorderedAccessView)
		{
			if (ShaderFrequency == SF_Pixel || ShaderFrequency == SF_Compute)
			{
				Binder.SetUAV(static_cast<FRHIUnorderedAccessView*>(Parameter.Resource), Parameter.Index, true);
			}
			else
			{
				checkf(false, TEXT("TShaderRHI Can't have compute shader to be set. UAVs are not supported on vertex, tessellation and geometry shaders."));
			}
		}
	}

	for (const FRHIShaderParameterResource& Parameter : InResourceParameters)
	{
		switch (Parameter.Type)
		{
		case FRHIShaderParameterResource::EType::Texture:
			Binder.SetTexture(static_cast<FRHITexture*>(Parameter.Resource), Parameter.Index);
			break;
		case FRHIShaderParameterResource::EType::ResourceView:
			Binder.SetSRV(static_cast<FRHIShaderResourceView*>(Parameter.Resource), Parameter.Index);
			break;
		case FRHIShaderParameterResource::EType::UnorderedAccessView:
			break;
		case FRHIShaderParameterResource::EType::Sampler:
			Binder.SetSampler(static_cast<FRHISamplerState*>(Parameter.Resource), Parameter.Index);
			break;
		case FRHIShaderParameterResource::EType::UniformBuffer:
			BindUniformBuffer(Binder.StateCache, Shader, Binder.Stage, Parameter.Index, static_cast<FRHIUniformBuffer*>(Parameter.Resource));
			break;
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		case FRHIShaderParameterResource::EType::ResourceCollection:
			Binder.SetResourceCollection(static_cast<FRHIResourceCollection*>(Parameter.Resource), Parameter.Index);
			break;
#endif
		default:
			checkf(false, TEXT("Unhandled resource type?"));
			break;
		}
	}
}

void FMetalRHICommandContext::RHISetShaderParameters(FRHIGraphicsShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters)
{
    const EShaderFrequency ShaderFrequency = Shader->GetFrequency();
    if (IsValidGraphicsFrequency(ShaderFrequency))
    {
        SetShaderParameters(
			StateCache
			, Shader
            , ShaderFrequency
            , InParametersData
            , InParameters
            , InResourceParameters
            , InBindlessParameters
        );
    }
    else
    {
        checkf(0, TEXT("Unsupported FRHIGraphicsShader Type '%s'!"), GetShaderFrequencyString(ShaderFrequency, false));
    }
}

void FMetalRHICommandContext::RHISetShaderParameters(FRHIComputeShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters)
{
    SetShaderParameters(
		StateCache
		, Shader
        , SF_Compute
        , InParametersData
        , InParameters
        , InResourceParameters
        , InBindlessParameters
    );
}

void FMetalRHICommandContext::RHISetStencilRef(uint32 StencilRef)
{
	StateCache.SetStencilRef(StencilRef);
}

void FMetalRHICommandContext::RHISetBlendFactor(const FLinearColor& BlendFactor)
{
	StateCache.SetBlendFactor(BlendFactor);
}

void FMetalRHICommandContext::SetRenderTargets(uint32 NumSimultaneousRenderTargets, const FRHIRenderTargetView* NewRenderTargets,
	const FRHIDepthRenderTargetView* NewDepthStencilTargetRHI)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
	FRHIDepthRenderTargetView DepthView;
	if (NewDepthStencilTargetRHI)
	{
		DepthView = *NewDepthStencilTargetRHI;
	}
	else
	{
		DepthView = FRHIDepthRenderTargetView(nullptr, ERenderTargetLoadAction::EClear, ERenderTargetStoreAction::ENoAction);
	}

	FRHISetRenderTargetsInfo Info(NumSimultaneousRenderTargets, NewRenderTargets, DepthView);
	SetRenderTargetsAndClear(Info);
}

void FMetalRHICommandContext::SetRenderTargetsAndClear(const FRHISetRenderTargetsInfo& RenderTargetsInfo)
{
    MTL_SCOPED_AUTORELEASE_POOL;
		
	FRHIRenderPassInfo PassInfo;
	bool bHasTarget = (RenderTargetsInfo.DepthStencilRenderTarget.Texture != nullptr);
	
	for (uint32 i = 0; i < RenderTargetsInfo.NumColorRenderTargets; i++)
	{
		if (RenderTargetsInfo.ColorRenderTarget[i].Texture)
		{
			PassInfo.ColorRenderTargets[i].RenderTarget = RenderTargetsInfo.ColorRenderTarget[i].Texture;
			PassInfo.ColorRenderTargets[i].ArraySlice = RenderTargetsInfo.ColorRenderTarget[i].ArraySliceIndex;
			PassInfo.ColorRenderTargets[i].MipIndex = RenderTargetsInfo.ColorRenderTarget[i].MipIndex;
			PassInfo.ColorRenderTargets[i].Action = MakeRenderTargetActions(RenderTargetsInfo.ColorRenderTarget[i].LoadAction, RenderTargetsInfo.ColorRenderTarget[i].StoreAction);
		bHasTarget = (RenderTargetsInfo.ColorRenderTarget[i].Texture != nullptr);
		}
	}
		
	if (RenderTargetsInfo.DepthStencilRenderTarget.Texture)
	{
		PassInfo.DepthStencilRenderTarget.DepthStencilTarget = RenderTargetsInfo.DepthStencilRenderTarget.Texture;
		PassInfo.DepthStencilRenderTarget.ExclusiveDepthStencil = RenderTargetsInfo.DepthStencilRenderTarget.GetDepthStencilAccess();
		PassInfo.DepthStencilRenderTarget.Action = MakeDepthStencilTargetActions(MakeRenderTargetActions(RenderTargetsInfo.DepthStencilRenderTarget.DepthLoadAction, RenderTargetsInfo.DepthStencilRenderTarget.DepthStoreAction), MakeRenderTargetActions(RenderTargetsInfo.DepthStencilRenderTarget.StencilLoadAction, RenderTargetsInfo.DepthStencilRenderTarget.GetStencilStoreAction()));
	}
		
	PassInfo.NumOcclusionQueries = UINT16_MAX;
	PassInfo.bOcclusionQueries = true;

	if (bHasTarget)
	{
		StateCache.SetRenderPassInfo(PassInfo, QueryBuffer->GetCurrentQueryBuffer());

		// Set the viewport to the full size of render target 0.
		if (RenderTargetsInfo.ColorRenderTarget[0].Texture)
		{
			const FRHIRenderTargetView& RenderTargetView = RenderTargetsInfo.ColorRenderTarget[0];
			FMetalSurface* RenderTarget = GetMetalSurfaceFromRHITexture(RenderTargetView.Texture);

			uint32 Width = FMath::Max((uint32)(RenderTarget->Texture->width() >> RenderTargetView.MipIndex), (uint32)1);
			uint32 Height = FMath::Max((uint32)(RenderTarget->Texture->height() >> RenderTargetView.MipIndex), (uint32)1);

			RHISetViewport(0, 0, 0.0f, Width, Height, 1.0f);
		}
	}
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::CommitRenderResourceTables()
{
	SCOPE_CYCLE_COUNTER(STAT_MetalCommitRenderResourceTablesTime);

#if ENABLE_RHI_VALIDATION
	StateCache.CommitRenderResources(&Encoder, Tracker);
#else
	StateCache.CommitRenderResources(&Encoder, nullptr);
#endif

	if(!IsMetalBindlessEnabled())
	{
		StateCache.CommitResourceTable(EMetalShaderStages::Vertex, MTL::FunctionTypeVertex, &Encoder);

		FMetalGraphicsPipelineState const* BoundShaderState = StateCache.GetGraphicsPSO();
		
		if (BoundShaderState->VertexShader->SideTableBinding >= 0)
		{
			Encoder.SetShaderSideTable(MTL::FunctionTypeVertex, BoundShaderState->VertexShader->SideTableBinding);
			StateCache.SetShaderBuffer(EMetalShaderStages::Vertex, nullptr, nullptr, 0, 0, BoundShaderState->VertexShader->SideTableBinding, MTL::ResourceUsage(0));
		}
		
		if (IsValidRef(BoundShaderState->PixelShader))
		{
			StateCache.CommitResourceTable(EMetalShaderStages::Pixel, MTL::FunctionTypeFragment, &Encoder);
			if (BoundShaderState->PixelShader->SideTableBinding >= 0)
			{
				Encoder.SetShaderSideTable(MTL::FunctionTypeFragment, BoundShaderState->PixelShader->SideTableBinding);
				StateCache.SetShaderBuffer(EMetalShaderStages::Pixel, nullptr, nullptr, 0, 0, BoundShaderState->PixelShader->SideTableBinding, MTL::ResourceUsage(0));
			}
		}
	}
}

template<typename TEnc>
bool TMetalRHICommandContext<TEnc>::PrepareToDraw(uint32 PrimitiveType)
{
	SCOPE_CYCLE_COUNTER(STAT_MetalPrepareDrawTime);
	FMetalGraphicsPipelineState* CurrentPSO = StateCache.GetGraphicsPSO();
	check(CurrentPSO);
	
	FMetalHashedVertexDescriptor const& VertexDesc = CurrentPSO->VertexDeclaration->Layout;
	
	// Validate the vertex layout in debug mode, or when the validation layer is enabled for development builds.
	// Other builds will just crash & burn if it is incorrect.
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
	if(Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelValidation)
	{
		MTLVertexDescriptorPtr Layout = VertexDesc.VertexDesc;
		
		if(Layout && Layout->layouts())
		{
			for (uint32 i = 0; i < MaxVertexElementCount; i++)
			{
				auto Attribute = Layout->attributes()->object(i);
				if(Attribute && Attribute->format() > MTL::VertexFormatInvalid)
				{
					auto BufferLayout = Layout->layouts()->object(Attribute->bufferIndex());
					uint32 BufferLayoutStride = BufferLayout ? BufferLayout->stride() : 0;
					
					uint32 BufferIndex = METAL_TO_UNREAL_BUFFER_INDEX(Attribute->bufferIndex());
					
					if (CurrentPSO->VertexShader->Bindings.InOutMask.IsFieldEnabled(BufferIndex))
					{
						uint64 MetalSize = StateCache.GetVertexBufferSize(BufferIndex);
						
						// If the vertex attribute is required and either no Metal buffer is bound or the size of the buffer is smaller than the stride, or the stride is explicitly specified incorrectly then the layouts don't match.
						if (BufferLayoutStride > 0 && MetalSize < BufferLayoutStride)
						{
							FString Report = FString::Printf(TEXT("Vertex Layout Mismatch: Index: %lld, Len: %lld, Decl. Stride: %d"), Attribute->bufferIndex(), MetalSize, BufferLayoutStride);
							UE_LOGF(LogMetal, Warning, "%ls", *Report);
						}
					}
				}
			}
		}
	}
#endif
	
	return true;
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::PrepareToRender(uint32 PrimitiveType)
{
	SCOPE_CYCLE_COUNTER(STAT_MetalPrepareToRenderTime);

	check(Encoder.IsRenderCommandEncoderActive());

	// Set raster state
	StateCache.SetRenderState(&Encoder);

	// Bind shader resources
	CommitRenderResourceTables();

	StateCache.SetRenderPipelineState(&Encoder);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::PrepareToDispatch()
{
	SCOPE_CYCLE_COUNTER(STAT_MetalPrepareToDispatchTime);

	check(Encoder.GetCommandBuffer());
	check(Encoder.IsComputeCommandEncoderActive());

	// Bind shader resources
#if ENABLE_RHI_VALIDATION
	StateCache.CommitComputeResources(&Encoder, Tracker);
#else
	StateCache.CommitComputeResources(&Encoder, nullptr);
#endif

	if(!IsMetalBindlessEnabled())
	{
		StateCache.CommitResourceTable(EMetalShaderStages::Compute, MTL::FunctionTypeKernel, &Encoder);

		FMetalComputeShader const* ComputeShader = StateCache.GetComputeShader();
		if (ComputeShader->SideTableBinding >= 0)
		{
			Encoder.SetShaderSideTable(MTL::FunctionTypeKernel, ComputeShader->SideTableBinding);
			StateCache.SetShaderBuffer(EMetalShaderStages::Compute, nullptr, nullptr, 0, 0, ComputeShader->SideTableBinding, MTL::ResourceUsage(0));
		}
	}

	StateCache.SetComputePipelineState(&Encoder);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDrawPrimitive(uint32 BaseVertexIndex, uint32 NumPrimitives, uint32 NumInstances)
{
    MTL_SCOPED_AUTORELEASE_POOL;
	SCOPE_CYCLE_COUNTER(STAT_MetalDrawCallTime);

	EPrimitiveType PrimitiveType = StateCache.GetPrimitiveType();

	// how many verts to render
	uint32 NumVertices = GetVertexCountForPrimitiveCount(NumPrimitives, PrimitiveType);
	
	RHI_DRAW_CALL_STATS(PrimitiveType, NumVertices, NumPrimitives, NumInstances);

	NumInstances = FMath::Max(NumInstances, 1u);
	
	PrepareToRender(PrimitiveType);

	// Flush any pending barriers before draw (Metal 4 only, no-op for Metal 3)
	Encoder.FlushBarriers();

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS && METAL_USE_METAL_SHADER_CONVERTER
	if (IsValidRef(StateCache.GetGraphicsPSO()->GeometryShader))
	{
		DrawGeometryShaderEmulation(Encoder, StateCache, PrimitiveType, FMetalGeometryEmulationIndexBuffer(),
			NumVertices, NumInstances, 0 /*FirstInstance*/, BaseVertexIndex, 0 /*BaseVertex*/);
		return;
	}
#endif

	bool bBindless = false;
#if METAL_USE_METAL_SHADER_CONVERTER
	bBindless = IsMetalBindlessEnabled();
	if (bBindless)
	{
		StateCache.IRMapVertexBuffers(&Encoder);
	}
#endif
	Encoder.DrawPrimitives(TranslatePrimitiveType(PrimitiveType), BaseVertexIndex, NumVertices, NumInstances, 0, bBindless);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDrawPrimitiveIndirect(FRHIBuffer* ArgumentBufferRHI, uint32 ArgumentOffset)
{
    MTL_SCOPED_AUTORELEASE_POOL;

    if (Device.SupportsFeature(EMetalFeaturesIndirectBuffer))
    {
		check(Encoder.IsRenderCommandEncoderActive());

        SCOPE_CYCLE_COUNTER(STAT_MetalDrawCallTime);
        EPrimitiveType PrimitiveType = StateCache.GetPrimitiveType();

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS && METAL_USE_METAL_SHADER_CONVERTER
		if (IsUnsupportedIndirectGeometryShaderDraw(StateCache))
		{
			return;
		}
#endif

        RHI_DRAW_CALL_INC();
        FMetalRHIBuffer* ArgumentBuffer = ResourceCast(ArgumentBufferRHI);

		FMetalBufferPtr TheBackingBuffer = ArgumentBuffer->GetCurrentBuffer();
		check(TheBackingBuffer);

		PrepareToRender(PrimitiveType);

		Encoder.FlushBarriers();

		bool bBindless = false;
#if METAL_USE_METAL_SHADER_CONVERTER
		bBindless = IsMetalBindlessEnabled();
		if (bBindless)
		{
			StateCache.IRMapVertexBuffers(&Encoder);
		}
#endif
		Encoder.DrawPrimitivesIndirect(TranslatePrimitiveType(PrimitiveType), TheBackingBuffer, ArgumentOffset, bBindless);
	}
    else
    {
        NOT_SUPPORTED("RHIDrawPrimitiveIndirect");
    }
}

#if PLATFORM_SUPPORTS_MESH_SHADERS
template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDispatchMeshShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ)
{
    MTL_SCOPED_AUTORELEASE_POOL;

	RHI_DRAW_CALL_INC();

#if METAL_USE_METAL_SHADER_CONVERTER
	uint32 PrimitiveType = StateCache.GetPrimitiveType();

	PrepareToRender(PrimitiveType);

	Encoder.FlushBarriers();

	if (IsMetalBindlessEnabled())
	{
		IRBindDirectMeshDrawArguments(&Encoder, TranslatePrimitiveType(PrimitiveType), ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ, StateCache);
	}

	MTL::Size ThreadsPerObjectThreadgroup;
	MTL::Size ThreadsPerMeshThreadgroup;
	GetMeshThreadgroupSizes(StateCache, ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);

	EncodeDrawMeshThreadgroups(Encoder, MTL::Size::Make(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ), ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);
#else
	NOT_SUPPORTED("RHIDispatchMeshShader");
#endif
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDispatchIndirectMeshShader(FRHIBuffer* ArgumentBufferRHI, uint32 ArgumentOffset)
{
    MTL_SCOPED_AUTORELEASE_POOL;

	RHI_DRAW_CALL_INC();

#if METAL_USE_METAL_SHADER_CONVERTER
	uint32 PrimitiveType = StateCache.GetPrimitiveType();

	FMetalRHIBuffer* ArgumentBuffer = ResourceCast(ArgumentBufferRHI);

	FMetalBufferPtr TheBackingBuffer = ArgumentBuffer->GetCurrentBuffer();
	check(TheBackingBuffer);

	PrepareToRender(PrimitiveType);

	Encoder.FlushBarriers();

	if(IsMetalBindlessEnabled())
	{
		IRBindIndirectMeshDrawArguments(&Encoder, TranslatePrimitiveType(PrimitiveType), TheBackingBuffer, ArgumentOffset, StateCache);
	}

	MTL::Size ThreadsPerObjectThreadgroup;
	MTL::Size ThreadsPerMeshThreadgroup;
	GetMeshThreadgroupSizes(StateCache, ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);

	EncodeDrawMeshThreadgroupsIndirect(Encoder, TheBackingBuffer, ArgumentOffset, ThreadsPerObjectThreadgroup, ThreadsPerMeshThreadgroup);
#else
	NOT_SUPPORTED("RHIDispatchIndirectMeshShader");
#endif
}
#endif

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDrawIndexedPrimitive(FRHIBuffer* IndexBufferRHI, int32 BaseVertexIndex, uint32 FirstInstance,
	uint32 NumVertices, uint32 StartIndex, uint32 NumPrimitives, uint32 NumInstances)
{
    MTL_SCOPED_AUTORELEASE_POOL;

	SCOPE_CYCLE_COUNTER(STAT_MetalDrawCallTime);
	checkf(GRHISupportsBaseVertexIndex || BaseVertexIndex == 0, TEXT("BaseVertexIndex must be 0, see GRHISupportsBaseVertexIndex"));
	checkf(GRHISupportsFirstInstance || FirstInstance == 0, TEXT("FirstInstance must be 0, see GRHISupportsFirstInstance"));
	check(Encoder.IsRenderCommandEncoderActive());
	
	EPrimitiveType PrimitiveType = StateCache.GetPrimitiveType();
	
	RHI_DRAW_CALL_STATS(PrimitiveType, NumVertices, NumPrimitives, NumInstances);

	FMetalRHIBuffer* IndexBuffer = ResourceCast(IndexBufferRHI);
	
	if(!PrepareToDraw(PrimitiveType))
	{
		return;
	}
	
	// We need at least one to cover all use cases
	NumInstances = FMath::Max(NumInstances,1u);
	
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
	{
		FMetalGraphicsPipelineState* PipelineState = StateCache.GetGraphicsPSO();
		check(PipelineState != nullptr);
		FMetalVertexDeclaration* VertexDecl = PipelineState->VertexDeclaration;
		check(VertexDecl != nullptr);
		
		// Set our local copy and try to disprove the passed in value
		uint32 ClampedNumInstances = NumInstances;
		const CrossCompiler::FShaderBindingInOutMask& InOutMask = PipelineState->VertexShader->Bindings.InOutMask;

		// I think it is valid to have no elements in this list
		for(int VertexElemIdx = 0;VertexElemIdx < VertexDecl->Elements.Num();++VertexElemIdx)
		{
			FVertexElement const & VertexElem = VertexDecl->Elements[VertexElemIdx];
			if(VertexElem.Stride > 0 && VertexElem.bUseInstanceIndex && InOutMask.IsFieldEnabled(VertexElem.AttributeIndex))
			{
				uint32 AvailElementCount = 0;
				
				uint32 BufferSize = StateCache.GetVertexBufferSize(VertexElem.StreamIndex);
				uint32 ElementCount = (BufferSize / VertexElem.Stride);
				
				if(ElementCount > FirstInstance)
				{
					AvailElementCount = ElementCount - FirstInstance;
				}
				
				ClampedNumInstances = FMath::Clamp<uint32>(ClampedNumInstances, 0, AvailElementCount);
				
				if(ClampedNumInstances < NumInstances)
				{
					// Setting NumInstances to ClampedNumInstances would fix any visual rendering bugs resulting from this bad call but these draw calls are wrong - don't hide the issue
					UE_LOGF(LogMetal, Error, "Metal DrawIndexedPrimitive requested to draw %d Instances but vertex stream only has %d instance data available. ShaderName: %ls, Deficient Attribute Index: %u", NumInstances, ClampedNumInstances,
						   PipelineState->PixelShader->GetShaderName(), VertexElem.AttributeIndex);
				}
			}
		}
	}
#endif

	PrepareToRender(PrimitiveType);

	Encoder.FlushBarriers();

	NS::UInteger NumIndices = GetVertexCountForPrimitiveCount(NumPrimitives, PrimitiveType);
	uint32 IndexStride = IndexBuffer->GetStride();

	const FMetalBufferPtr& IndexBufferPtr = IndexBuffer->GetCurrentBuffer();
	MTL::IndexType IndexType = ((IndexStride == 2) ? MTL::IndexTypeUInt16 : MTL::IndexTypeUInt32);

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS && METAL_USE_METAL_SHADER_CONVERTER
	if (IsValidRef(StateCache.GetGraphicsPSO()->GeometryShader))
	{
		FMetalGeometryEmulationIndexBuffer EmulationIndexBuffer;
		EmulationIndexBuffer.IndexBuffer = IndexBufferPtr;
		EmulationIndexBuffer.IndexType = IndexType;
		DrawGeometryShaderEmulation(Encoder, StateCache, PrimitiveType, EmulationIndexBuffer,
			(uint32)NumIndices, NumInstances, FirstInstance, StartIndex, BaseVertexIndex);
		return;
	}
#endif

	bool bBindless = false;
#if METAL_USE_METAL_SHADER_CONVERTER
	bBindless = IsMetalBindlessEnabled();
	if (bBindless)
	{
		StateCache.IRMapVertexBuffers(&Encoder);
	}
#endif

	Encoder.DrawIndexedPrimitives(TranslatePrimitiveType(PrimitiveType), NumIndices, IndexType, IndexBufferPtr,
		StartIndex * IndexStride, NumInstances, BaseVertexIndex, FirstInstance, bBindless);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBufferRHI, FRHIBuffer* ArgumentBufferRHI, uint32 ArgumentOffset)
{
    MTL_SCOPED_AUTORELEASE_POOL;

	if (Device.SupportsFeature(EMetalFeaturesIndirectBuffer))
	{
		SCOPE_CYCLE_COUNTER(STAT_MetalDrawCallTime);
		check(Encoder.IsRenderCommandEncoderActive());

		EPrimitiveType PrimitiveType = StateCache.GetPrimitiveType();

		if(!PrepareToDraw(PrimitiveType))
		{
			return;
		}

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS && METAL_USE_METAL_SHADER_CONVERTER
		if (IsUnsupportedIndirectGeometryShaderDraw(StateCache))
		{
			return;
		}
#endif

		RHI_DRAW_CALL_INC();
		FMetalRHIBuffer* IndexBuffer = ResourceCast(IndexBufferRHI);
		FMetalRHIBuffer* ArgumentsBuffer = ResourceCast(ArgumentBufferRHI);

		const FMetalBufferPtr& TheBackingIndexBuffer = IndexBuffer->GetCurrentBuffer();
		const FMetalBufferPtr& TheBackingBuffer = ArgumentsBuffer->GetCurrentBuffer();

		check(TheBackingIndexBuffer);
		check(TheBackingBuffer);

		PrepareToRender(PrimitiveType);

		Encoder.FlushBarriers();

		bool bBindless = false;
#if METAL_USE_METAL_SHADER_CONVERTER
		bBindless = IsMetalBindlessEnabled();
		if (bBindless)
		{
			StateCache.IRMapVertexBuffers(&Encoder);
		}
#endif
		Encoder.DrawIndexedPrimitivesIndirect(TranslatePrimitiveType(PrimitiveType), IndexBuffer->GetIndexType(),
			TheBackingIndexBuffer, TheBackingBuffer, ArgumentOffset, bBindless);
	}
	else
	{
		NOT_SUPPORTED("RHIDrawIndexedPrimitiveIndirect");
	}
}

void FMetalRHICommandContext::RHIClearMRT(bool bClearColor,int32 NumClearColors,const FLinearColor* ClearColorArray,bool bClearDepth,float Depth,bool bClearStencil,uint32 Stencil)
{
	NOT_SUPPORTED("RHIClearMRT");
}

void FMetalRHICommandContext::RHISetDepthBounds(float MinDepth, float MaxDepth)
{
	METAL_IGNORED(FMetalRHICommandContextSetDepthBounds);
}

void FMetalRHICommandContext::RHIDispatchComputeShaderBundle(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches,
	ERHIShaderBundleMethod Method)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MetalDispatchComputeShaderBundle);
	check(GMetalShaderBundleMode >= 1);
	check(ShaderBundle != nullptr && RecordArgBuffer != nullptr);

	if (Method == ERHIShaderBundleMethod::Native && GMetalShaderBundleMode >= 2
		&& DispatchComputeShaderBundleNative(ShaderBundle, RecordArgBuffer, SharedBindlessParameters, Dispatches))
	{
		return;
	}

	TRHICommandList_RecursiveHazardous<FMetalRHICommandContext> RHICmdList(this);
	UE::RHICore::DispatchShaderBundleEmulation(RHICmdList, ShaderBundle, RecordArgBuffer, SharedBindlessParameters, Dispatches);
}

void FMetalRHICommandContext::RHIDispatchGraphicsShaderBundle(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	const FRHIShaderBundleGraphicsState& BundleState,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleGraphicsDispatch> Dispatches,
	ERHIShaderBundleMethod Method)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MetalDispatchGraphicsShaderBundle);
	check(GMetalShaderBundleMode >= 1);
	check(ShaderBundle != nullptr && RecordArgBuffer != nullptr);

	// Graphics bundles take the per-record loop at every mode; only compute bundles dispatch natively.
	TRHICommandList_RecursiveHazardous<FMetalRHICommandContext> RHICmdList(this);
	UE::RHICore::DispatchShaderBundleEmulation(RHICmdList, ShaderBundle, RecordArgBuffer, BundleState, SharedBindlessParameters, Dispatches);
}

#if PLATFORM_USES_FIXED_RHI_CLASS
#include "RHICommandListCommandExecutes.inl"
#endif

#define METAL_INSTANTIATE_CONTEXT_COMMANDS(TEnc) \
	template void TMetalRHICommandContext<TEnc>::RHIDispatchComputeShader(uint32, uint32, uint32); \
	template void TMetalRHICommandContext<TEnc>::RHIDispatchIndirectComputeShader(FRHIBuffer*, uint32); \
	template bool TMetalRHICommandContext<TEnc>::DispatchComputeShaderBundleNative(FRHIShaderBundle*, FRHIBuffer*, TConstArrayView<FRHIShaderParameterResource>, TConstArrayView<FRHIShaderBundleComputeDispatch>); \
	template void TMetalRHICommandContext<TEnc>::RHISetGraphicsPipelineState(FRHIGraphicsPipelineState*, uint32, bool); \
	template void TMetalRHICommandContext<TEnc>::RHIDrawPrimitive(uint32, uint32, uint32); \
	template void TMetalRHICommandContext<TEnc>::RHIDrawPrimitiveIndirect(FRHIBuffer*, uint32); \
	template void TMetalRHICommandContext<TEnc>::RHIDrawIndexedPrimitive(FRHIBuffer*, int32, uint32, uint32, uint32, uint32, uint32); \
	template void TMetalRHICommandContext<TEnc>::RHIDrawIndexedPrimitiveIndirect(FRHIBuffer*, FRHIBuffer*, uint32); \
	template void TMetalRHICommandContext<TEnc>::CommitRenderResourceTables(); \
	template void TMetalRHICommandContext<TEnc>::PrepareToRender(uint32); \
	template bool TMetalRHICommandContext<TEnc>::PrepareToDraw(uint32); \
	template void TMetalRHICommandContext<TEnc>::PrepareToDispatch();

METAL_INSTANTIATE_CONTEXT_COMMANDS(FMetal3CommandEncoder)
METAL_INSTANTIATE_CONTEXT_COMMANDS(FMetal4CommandEncoder)
#undef METAL_INSTANTIATE_CONTEXT_COMMANDS

#if PLATFORM_SUPPORTS_MESH_SHADERS
#define METAL_INSTANTIATE_CONTEXT_MESH(TEnc) \
	template void TMetalRHICommandContext<TEnc>::RHIDispatchMeshShader(uint32, uint32, uint32); \
	template void TMetalRHICommandContext<TEnc>::RHIDispatchIndirectMeshShader(FRHIBuffer*, uint32);

METAL_INSTANTIATE_CONTEXT_MESH(FMetal3CommandEncoder)
METAL_INSTANTIATE_CONTEXT_MESH(FMetal4CommandEncoder)
#undef METAL_INSTANTIATE_CONTEXT_MESH
#endif

