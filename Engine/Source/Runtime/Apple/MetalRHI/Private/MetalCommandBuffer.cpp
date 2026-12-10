// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCommandBuffer.cpp: Metal RHI command buffer and command tracing implementation.
=============================================================================*/

#include "MetalCommandBuffer.h"

#if METAL_DEBUG_OPTIONS
/**
 * Global toggle for Metal command tracing.
 * When enabled, all Metal commands are recorded and can be dumped on GPU errors.
 * Controlled via console variable r.Metal.CommandTracing
 */
bool GMetalCommandTracingEnabled = false;

static FAutoConsoleVariableRef CVarMetalCommandTracing(
	TEXT("r.Metal.CommandTracing"),
	GMetalCommandTracingEnabled,
	TEXT("Enable Metal command tracing for debugging GPU errors.\n")
	TEXT("When enabled, all Metal commands are recorded in the command buffer.\n")
	TEXT("On GPU error, the trace is dumped to the log.\n")
	TEXT("0: Disabled (default)\n")
	TEXT("1: Enabled"),
	ECVF_RenderThreadSafe
);
#endif // METAL_DEBUG_OPTIONS

FMetalCommandBuffer::~FMetalCommandBuffer()
{
	// Drop the command buffer before its allocator goes back to the pool, so a never-ended buffer is
	// gone before another thread can acquire and reset the allocator it was attached to.
	CommandBuffer->release();

	if (bIsMetal4 && CommandAllocator)
	{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		// Without same-frame reuse an ended buffer keeps its allocator until now.
		checkf(bCommandBufferEnded,
			TEXT("MTL4 command buffer %p destroyed without endCommandBuffer(); allocator %p (frame %llu) "
			     "would be recycled while still in use"),
			this, CommandAllocator, AllocatorFrameSignal);
#endif

		static_cast<FMetal4CommandQueue*>(&Queue)->ReleaseAllocator(CommandAllocator, AllocatorFrameSignal);
	}

	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(&Queue)->NotifyCommandBufferRetired(RetirementAllocator);
	}
}

#if METAL_DEBUG_OPTIONS

void FMetalCommandBuffer::AddTraceEntry(const FMetalTraceEntry& InEntry)
{
	FMetalTraceEntry Entry = InEntry;
	Entry.EncoderType = TraceEncoderType;
	Entry.EncoderIndex = TraceEncoderIndex;
	Entry.SequenceNumber = TraceSequenceNumber++;

	// Add to the trace array (with reasonable limit to prevent memory issues)
	constexpr uint32 MaxTraceEntries = 16384;
	if (CommandTrace.Num() < (int32)MaxTraceEntries)
	{
		CommandTrace.Add(Entry);
	}
}

void FMetalCommandBuffer::TraceBeginEncoder(EMetalTraceEncoderType EncoderType, const TCHAR* EncoderName)
{
	TraceEncoderType = EncoderType;
	TraceEncoderIndex++;

	FMetalTraceEntry Entry;
	switch (EncoderType)
	{
		case EMetalTraceEncoderType::Render:
			Entry.CommandType = EMetalTraceCommandType::BeginRenderEncoding;
			break;
		case EMetalTraceEncoderType::Compute:
			Entry.CommandType = EMetalTraceCommandType::BeginComputeEncoding;
			break;
		case EMetalTraceEncoderType::Blit:
			Entry.CommandType = EMetalTraceCommandType::BeginBlitEncoding;
			break;
		case EMetalTraceEncoderType::AccelerationStructure:
			Entry.CommandType = EMetalTraceCommandType::BeginAccelerationStructureEncoding;
			break;
		case EMetalTraceEncoderType::ParallelRender:
			Entry.CommandType = EMetalTraceCommandType::BeginParallelRenderEncoding;
			break;
		default:
			return;
	}

	if (EncoderName != nullptr)
	{
		FCStringAnsi::Strncpy(Entry.Data.DebugString, TCHAR_TO_ANSI(EncoderName), sizeof(Entry.Data.DebugString) - 1);
	}

	AddTraceEntry(Entry);
}

void FMetalCommandBuffer::TraceEndEncoder()
{
	FMetalTraceEntry Entry;
	Entry.CommandType = EMetalTraceCommandType::EndEncoding;
	AddTraceEntry(Entry);

	TraceEncoderType = EMetalTraceEncoderType::None;
}

FString FMetalCommandBuffer::GetTraceIdentity() const
{
	// A fault dump naming only the command buffer can't be lined up against the allocator that was
	// recycled under it.
	return FString::Printf(TEXT("Command Trace cb=%p mtl=%p alloc=%p frame=%llu"),
		this, CommandBuffer, TraceAllocator, AllocatorFrameSignal);
}

FString FMetalCommandBuffer::GetTraceLog() const
{
	FString Result;
	Result.Reserve(CommandTrace.Num() * 80); // Pre-allocate approximate size

	Result += FString::Printf(TEXT("%s (%d entries):\n"), *GetTraceIdentity(), CommandTrace.Num());
	Result += TEXT("--------------------------------------------------------------------------------\n");

	for (const FMetalTraceEntry& Entry : CommandTrace)
	{
		Result += FString::Printf(TEXT("[%4u] Enc[%u:%s] %s\n"),
			Entry.SequenceNumber,
			Entry.EncoderIndex,
			FMetalTraceEntry::GetEncoderTypeName(Entry.EncoderType),
			*Entry.ToString());
	}

	Result += TEXT("--------------------------------------------------------------------------------\n");
	return Result;
}

// Static helper function implementations for FMetalTraceEntry
const TCHAR* FMetalTraceEntry::GetCommandTypeName(EMetalTraceCommandType Type)
{
	static const TCHAR* Names[] =
	{
		// Command Buffer Lifecycle
		TEXT("CommandBufferCreate"),
		TEXT("CommandBufferCommit"),

		// Encoder Lifecycle
		TEXT("BeginRenderEncoding"),
		TEXT("BeginParallelRenderEncoding"),
		TEXT("BeginComputeEncoding"),
		TEXT("BeginBlitEncoding"),
		TEXT("BeginAccelerationStructureEncoding"),
		TEXT("EndEncoding"),

		// Render State - Pipeline
		TEXT("SetRenderPipelineState"),

		// Render State - Viewport/Scissor
		TEXT("SetViewport"),
		TEXT("SetScissorRect"),

		// Render State - Rasterizer
		TEXT("SetCullMode"),
		TEXT("SetFrontFacingWinding"),
		TEXT("SetDepthBias"),
		TEXT("SetTriangleFillMode"),
		TEXT("SetDepthClipMode"),

		// Render State - Blend/DepthStencil
		TEXT("SetBlendColor"),
		TEXT("SetDepthStencilState"),
		TEXT("SetStencilReferenceValue"),
		TEXT("SetVisibilityResultMode"),

		// Shader Resources - Buffers
		TEXT("SetShaderBuffer"),
		TEXT("SetShaderData"),
		TEXT("SetShaderBytes"),
		TEXT("SetShaderBufferOffset"),

		// Shader Resources - Textures/Samplers
		TEXT("SetShaderTexture"),
		TEXT("SetShaderSamplerState"),
		TEXT("SetShaderSideTable"),

		// Shader Resources - Acceleration Structures
		TEXT("SetShaderAccelerationStructure"),

		// Compute State
		TEXT("SetComputePipelineState"),

		// Draw Commands
		TEXT("DrawPrimitives"),
		TEXT("DrawPrimitivesIndirect"),
		TEXT("DrawIndexedPrimitives"),
		TEXT("DrawIndexedPrimitivesIndirect"),
		TEXT("DrawMeshThreadgroups"),
		TEXT("DrawMeshThreadgroupsIndirect"),

		// Compute Commands
		TEXT("DispatchThreadgroups"),
		TEXT("DispatchThreadgroupsIndirect"),

		// Blit Commands
		TEXT("FillBuffer"),
		TEXT("CopyBufferToBuffer"),
		TEXT("CopyBufferToTexture"),
		TEXT("CopyTextureToBuffer"),
		TEXT("CopyTextureToTexture"),

		// Acceleration Structure Commands
		TEXT("BuildAccelerationStructure"),
		TEXT("RefitAccelerationStructure"),
		TEXT("CopyAndCompactAccelerationStructure"),
		TEXT("CopyAccelerationStructure"),
		TEXT("WriteCompactedAccelerationStructureSize"),

		// Synchronization
		TEXT("BarrierAfterEncoderStages"),
		TEXT("BarrierAfterQueueStages"),
		TEXT("BarrierAfterStages"),
		TEXT("SignalEvent"),
		TEXT("WaitForEvent"),
		TEXT("SignalSharedEvent"),
		TEXT("WaitForSharedEvent"),

		// Debug
		TEXT("PushDebugGroup"),
		TEXT("PopDebugGroup"),
		TEXT("InsertDebugSignpost"),

		// Resource Usage
		TEXT("UseResource"),
		TEXT("UseHeap"),
		TEXT("CommitArgumentTables"),

		TEXT("Unknown")
	};

	static_assert(UE_ARRAY_COUNT(Names) == static_cast<uint8>(EMetalTraceCommandType::Max) + 1,
		"EMetalTraceCommandType and this name table are out of sync.");

	const uint8 Index = static_cast<uint8>(Type);
	if (Index < static_cast<uint8>(EMetalTraceCommandType::Max))
	{
		return Names[Index];
	}
	return TEXT("Unknown");
}

const TCHAR* FMetalTraceEntry::GetEncoderTypeName(EMetalTraceEncoderType Type)
{
	switch (Type)
	{
		case EMetalTraceEncoderType::None:                 return TEXT("None");
		case EMetalTraceEncoderType::Render:               return TEXT("Render");
		case EMetalTraceEncoderType::Compute:              return TEXT("Compute");
		case EMetalTraceEncoderType::Blit:                 return TEXT("Blit");
		case EMetalTraceEncoderType::AccelerationStructure: return TEXT("AccelStruct");
		case EMetalTraceEncoderType::ParallelRender:       return TEXT("ParallelRender");
		default:                                            return TEXT("Unknown");
	}
}

/** Convert MTL::Stages bitmask to a human-readable string */
static FString GetStagesString(uint32 Stages)
{
	if (Stages == 0)
	{
		return TEXT("None");
	}

	// Treat StageAll (0xFFFFFFFF) or all-8-stages (0x1FF) as All
	if (Stages == 0xFFFFFFFF || Stages == 0x1FF)
	{
		return TEXT("All");
	}

	TArray<const TCHAR*> StageNames;

	// MTL::Stages values (from Metal headers):
	// StageVertex = 1 << 0
	// StageFragment = 1 << 1
	// StageTile = 1 << 2
	// StageObject = 1 << 3
	// StageMesh = 1 << 4
	// StageDispatch (Compute) = 1 << 5
	// StageBlit = 1 << 6
	// StageAccelerationStructure = 1 << 7

	if (Stages & (1 << 0)) StageNames.Add(TEXT("Vertex"));
	if (Stages & (1 << 1)) StageNames.Add(TEXT("Fragment"));
	if (Stages & (1 << 2)) StageNames.Add(TEXT("Tile"));
	if (Stages & (1 << 3)) StageNames.Add(TEXT("Object"));
	if (Stages & (1 << 4)) StageNames.Add(TEXT("Mesh"));
	if (Stages & (1 << 5)) StageNames.Add(TEXT("Dispatch"));
	if (Stages & (1 << 6)) StageNames.Add(TEXT("Blit"));
	if (Stages & (1 << 7)) StageNames.Add(TEXT("AccelStruct"));

	if (StageNames.Num() == 0)
	{
		return FString::Printf(TEXT("0x%X"), Stages);
	}

	return FString::Join(StageNames, TEXT("|"));
}

/** Convert MTL4::VisibilityOptions to a human-readable string */
static FString GetVisibilityString(uint32 Visibility)
{
	TArray<const TCHAR*> VisNames;

	// MTL4::VisibilityOptions:
	// VisibilityOptionDevice = 1 << 0
	// VisibilityOptionResourceAlias = 1 << 1

	if (Visibility & (1 << 0)) VisNames.Add(TEXT("Device"));
	if (Visibility & (1 << 1)) VisNames.Add(TEXT("ResourceAlias"));

	if (VisNames.Num() == 0)
	{
		return FString::Printf(TEXT("0x%X"), Visibility);
	}

	return FString::Join(VisNames, TEXT("|"));
}

FString FMetalTraceEntry::ToString() const
{
	FString Result = GetCommandTypeName(CommandType);

	// Add command-specific details
	switch (CommandType)
	{
		case EMetalTraceCommandType::DrawPrimitives:
		case EMetalTraceCommandType::DrawIndexedPrimitives:
			Result += FString::Printf(TEXT(" (Verts/Indices=%u, Instances=%u, BaseVert=%u, FirstInst=%u, PrimType=%u)"),
				Data.Draw.VertexOrIndexCount,
				Data.Draw.InstanceCount,
				Data.Draw.BaseVertexOrThreadgroupX,
				Data.Draw.FirstInstanceOrThreadgroupY,
				Data.Draw.PrimitiveType);
			break;

		case EMetalTraceCommandType::DrawPrimitivesIndirect:
		case EMetalTraceCommandType::DrawIndexedPrimitivesIndirect:
			Result += TEXT(" (Indirect)");
			break;

		case EMetalTraceCommandType::DispatchThreadgroups:
			Result += FString::Printf(TEXT(" (X=%u, Y=%u, Z=%u)"),
				Data.Draw.BaseVertexOrThreadgroupX,
				Data.Draw.FirstInstanceOrThreadgroupY,
				Data.Draw.ThreadgroupZ);
			break;

		case EMetalTraceCommandType::DispatchThreadgroupsIndirect:
			Result += TEXT(" (Indirect)");
			break;

		case EMetalTraceCommandType::SetShaderBuffer:
			Result += FString::Printf(TEXT(" (FuncType=%u, Index=%u, Offset=%u, Length=%u, Addr=0x%llX)"),
				Data.Buffer.FunctionType,
				Data.Buffer.Index,
				Data.Buffer.Offset,
				Data.Buffer.Length,
				Data.Buffer.BufferAddress);
			break;

		case EMetalTraceCommandType::SetShaderTexture:
			Result += FString::Printf(TEXT(" (FuncType=%u, Index=%u, Usage=%u, Handle=0x%llX)"),
				Data.Texture.FunctionType,
				Data.Texture.Index,
				Data.Texture.Usage,
				Data.Texture.TextureHandle);
			break;

		case EMetalTraceCommandType::SetRenderPipelineState:
		case EMetalTraceCommandType::SetComputePipelineState:
			Result += FString::Printf(TEXT(" (Handle=0x%llX)"),
				Data.Pipeline.PipelineHandle);
			break;

		case EMetalTraceCommandType::SetViewport:
			Result += FString::Printf(TEXT(" (%.0f,%.0f %.0fx%.0f, NumViewports=%u)"),
				Data.Viewport.OriginX,
				Data.Viewport.OriginY,
				Data.Viewport.Width,
				Data.Viewport.Height,
				Data.Viewport.NumViewports);
			break;

		case EMetalTraceCommandType::PushDebugGroup:
		case EMetalTraceCommandType::InsertDebugSignpost:
			if (Data.DebugString[0] != '\0')
			{
				Result += FString::Printf(TEXT(" (\"%s\")"), ANSI_TO_TCHAR(Data.DebugString));
			}
			break;

		case EMetalTraceCommandType::CopyBufferToBuffer:
			Result += FString::Printf(TEXT(" (Src=0x%llX+%u -> Dst=0x%llX+%u, Size=%u)"),
				Data.Copy.SourceHandle,
				Data.Copy.SourceInfo,
				Data.Copy.DestHandle,
				Data.Copy.DestInfo,
				Data.Copy.SizeX);
			break;

		case EMetalTraceCommandType::CopyTextureToTexture:
			Result += FString::Printf(TEXT(" (Src=0x%llX[slice=%u,level=%u] -> Dst=0x%llX[slice=%u,level=%u], Size=%ux%ux%u)"),
				Data.Copy.SourceHandle,
				Data.Copy.SourceInfo >> 16,
				Data.Copy.SourceInfo & 0xFFFF,
				Data.Copy.DestHandle,
				Data.Copy.DestInfo >> 16,
				Data.Copy.DestInfo & 0xFFFF,
				Data.Copy.SizeX,
				Data.Copy.SizeY,
				Data.Copy.SizeZ);
			break;

		case EMetalTraceCommandType::CopyBufferToTexture:
			Result += FString::Printf(TEXT(" (SrcBuf=0x%llX+%u -> DstTex=0x%llX[slice=%u,level=%u], Size=%ux%ux%u)"),
				Data.Copy.SourceHandle,
				Data.Copy.SourceInfo,
				Data.Copy.DestHandle,
				Data.Copy.DestInfo >> 16,
				Data.Copy.DestInfo & 0xFFFF,
				Data.Copy.SizeX,
				Data.Copy.SizeY,
				Data.Copy.SizeZ);
			break;

		case EMetalTraceCommandType::CopyTextureToBuffer:
			Result += FString::Printf(TEXT(" (SrcTex=0x%llX[slice=%u,level=%u] -> DstBuf=0x%llX+%u, Size=%ux%ux%u)"),
				Data.Copy.SourceHandle,
				Data.Copy.SourceInfo >> 16,
				Data.Copy.SourceInfo & 0xFFFF,
				Data.Copy.DestHandle,
				Data.Copy.DestInfo,
				Data.Copy.SizeX,
				Data.Copy.SizeY,
				Data.Copy.SizeZ);
			break;

		case EMetalTraceCommandType::BarrierAfterEncoderStages:
		case EMetalTraceCommandType::BarrierAfterQueueStages:
			Result += FString::Printf(TEXT(" (Before=%s, After=%s, Vis=%s)"),
				*GetStagesString(Data.Barrier.BeforeStages),
				*GetStagesString(Data.Barrier.AfterStages),
				*GetVisibilityString(Data.Barrier.Visibility));
			break;

		case EMetalTraceCommandType::BeginRenderEncoding:
		case EMetalTraceCommandType::BeginParallelRenderEncoding:
		case EMetalTraceCommandType::BeginComputeEncoding:
		case EMetalTraceCommandType::BeginBlitEncoding:
		case EMetalTraceCommandType::BeginAccelerationStructureEncoding:
			if (Data.DebugString[0] != '\0')
			{
				Result += FString::Printf(TEXT(" [%s]"), ANSI_TO_TCHAR(Data.DebugString));
			}
			break;

		default:
			break;
	}

	return Result;
}

#endif // METAL_DEBUG_OPTIONS
