// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCommandTrace.h: Metal RHI command tracing definitions for debug builds.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"

#if METAL_DEBUG_OPTIONS

/**
 * Enumeration of all traceable Metal command types.
 * Organized by category for easier debugging and log readability.
 */
enum class EMetalTraceCommandType : uint8
{
	// Command Buffer Lifecycle
	CommandBufferCreate,
	CommandBufferCommit,

	// Encoder Lifecycle
	BeginRenderEncoding,
	BeginParallelRenderEncoding,
	BeginComputeEncoding,
	BeginBlitEncoding,
	BeginAccelerationStructureEncoding,
	EndEncoding,

	// Render State - Pipeline
	SetRenderPipelineState,

	// Render State - Viewport/Scissor
	SetViewport,
	SetScissorRect,

	// Render State - Rasterizer
	SetCullMode,
	SetFrontFacingWinding,
	SetDepthBias,
	SetTriangleFillMode,
	SetDepthClipMode,

	// Render State - Blend/DepthStencil
	SetBlendColor,
	SetDepthStencilState,
	SetStencilReferenceValue,
	SetVisibilityResultMode,

	// Shader Resources - Buffers
	SetShaderBuffer,
	SetShaderData,
	SetShaderBytes,
	SetShaderBufferOffset,

	// Shader Resources - Textures/Samplers
	SetShaderTexture,
	SetShaderSamplerState,
	SetShaderSideTable,

	// Shader Resources - Acceleration Structures
	SetShaderAccelerationStructure,

	// Compute State
	SetComputePipelineState,

	// Draw Commands
	DrawPrimitives,
	DrawPrimitivesIndirect,
	DrawIndexedPrimitives,
	DrawIndexedPrimitivesIndirect,
	DrawMeshThreadgroups,
	DrawMeshThreadgroupsIndirect,

	// Compute Commands
	DispatchThreadgroups,
	DispatchThreadgroupsIndirect,

	// Blit Commands
	FillBuffer,
	CopyBufferToBuffer,
	CopyBufferToTexture,
	CopyTextureToBuffer,
	CopyTextureToTexture,

	// Acceleration Structure Commands
	BuildAccelerationStructure,
	RefitAccelerationStructure,
	CopyAndCompactAccelerationStructure,
	CopyAccelerationStructure,
	WriteCompactedAccelerationStructureSize,

	// Synchronization
	BarrierAfterEncoderStages,
	BarrierAfterQueueStages,
	BarrierAfterStages,
	SignalEvent,
	WaitForEvent,
	SignalSharedEvent,
	WaitForSharedEvent,

	// Debug
	PushDebugGroup,
	PopDebugGroup,
	InsertDebugSignpost,

	// Resource Usage
	UseResource,
	UseHeap,
	CommitArgumentTables,

	Max
};

/** Encoder type for trace context */
enum class EMetalTraceEncoderType : uint8
{
	None = 0,
	Render = 1,
	Compute = 2,
	Blit = 3,
	AccelerationStructure = 4,
	ParallelRender = 5
};

/**
 * Compact trace entry structure.
 * Designed for efficient storage while capturing essential debugging information.
 */
struct FMetalTraceEntry
{
	EMetalTraceCommandType CommandType;

	EMetalTraceEncoderType EncoderType;

	/** Which encoder pass within this command buffer (incremented on each BeginXxxEncoding) */
	uint16 EncoderIndex;

	/** Global command sequence number within the command buffer */
	uint32 SequenceNumber;

	/** Command-specific data stored in a union for space efficiency */
	union FTraceData
	{
		/** Draw command parameters */
		struct
		{
			uint32 VertexOrIndexCount;
			uint32 InstanceCount;
			uint32 BaseVertexOrThreadgroupX;
			uint32 FirstInstanceOrThreadgroupY;
			uint32 ThreadgroupZ;
			uint8 PrimitiveType;
			uint8 IndexType;
		} Draw;

		/** Buffer binding parameters */
		struct
		{
			uint64 BufferAddress;
			uint32 Offset;
			uint32 Length;
			uint8 FunctionType;
			uint8 Index;
		} Buffer;

		/** Texture binding parameters */
		struct
		{
			uint64 TextureHandle;
			uint8 FunctionType;
			uint8 Index;
			uint8 Usage;
		} Texture;

		/** Pipeline state parameters */
		struct
		{
			uint64 PipelineHandle;
		} Pipeline;

		/** Copy operation parameters (buffer/texture copies) */
		struct
		{
			uint64 SourceHandle;    // Source buffer/texture pointer
			uint64 DestHandle;      // Dest buffer/texture pointer
			uint32 SizeX;           // Width in pixels or size in bytes
			uint32 SizeY;           // Height in pixels (0 for buffer copies)
			uint32 SizeZ;           // Depth in pixels (0 for 2D)
			uint32 SourceInfo;      // For buffers: offset. For textures: slice<<16|level
			uint32 DestInfo;        // For buffers: offset. For textures: slice<<16|level
		} Copy;

		/** Viewport parameters */
		struct
		{
			double OriginX;
			double OriginY;
			double Width;
			double Height;
			uint32 NumViewports;
		} Viewport;

		/** Barrier parameters (Metal 4) */
		struct
		{
			uint32 BeforeStages;    // MTL::Stages
			uint32 AfterStages;     // MTL::Stages
			uint32 Visibility;      // MTL4::VisibilityOptions
		} Barrier;

		/** Debug string (truncated for space) */
		char DebugString[40];

		/** Raw data for other commands */
		uint8 RawData[40];

		FTraceData() { FMemory::Memzero(this, sizeof(FTraceData)); }
	} Data;

	FMetalTraceEntry()
		: CommandType(EMetalTraceCommandType::Max)
		, EncoderType(EMetalTraceEncoderType::None)
		, EncoderIndex(0)
		, SequenceNumber(0)
	{
	}

	/** Get human-readable description of this trace entry */
	FString ToString() const;

	/** Get the command type name as a string */
	static const TCHAR* GetCommandTypeName(EMetalTraceCommandType Type);

	/** Get the encoder type name as a string */
	static const TCHAR* GetEncoderTypeName(EMetalTraceEncoderType Type);
};

/** Runtime toggle for command tracing - can be controlled via console variable */
extern bool GMetalCommandTracingEnabled;

/**
 * Main tracing macro - adds a trace entry to the command buffer.
 * This is the core macro that all other trace macros build upon.
 *
 * Usage: METAL_TRACE_CMD(CommandBuffer, CommandType, { entry setup code })
 */
#define METAL_TRACE_CMD(CmdBuf, Type, SetupCode) \
	if (GMetalCommandTracingEnabled && (CmdBuf) != nullptr) { \
		FMetalTraceEntry TraceEntry; \
		TraceEntry.CommandType = EMetalTraceCommandType::Type; \
		SetupCode; \
		(CmdBuf)->AddTraceEntry(TraceEntry); \
	}

#define METAL_TRACE_CMD_SIMPLE(CmdBuf, Type) \
	METAL_TRACE_CMD(CmdBuf, Type, {})

#define METAL_TRACE_DRAW(CmdBuf, Type, PrimType, VertCount, InstCount, BaseVert, FirstInst) \
	METAL_TRACE_CMD(CmdBuf, Type, { \
		TraceEntry.Data.Draw.PrimitiveType = static_cast<uint8>(PrimType); \
		TraceEntry.Data.Draw.VertexOrIndexCount = VertCount; \
		TraceEntry.Data.Draw.InstanceCount = InstCount; \
		TraceEntry.Data.Draw.BaseVertexOrThreadgroupX = BaseVert; \
		TraceEntry.Data.Draw.FirstInstanceOrThreadgroupY = FirstInst; \
	})

#define METAL_TRACE_DISPATCH(CmdBuf, Type, X, Y, Z) \
	METAL_TRACE_CMD(CmdBuf, Type, { \
		TraceEntry.Data.Draw.BaseVertexOrThreadgroupX = X; \
		TraceEntry.Data.Draw.FirstInstanceOrThreadgroupY = Y; \
		TraceEntry.Data.Draw.ThreadgroupZ = Z; \
	})

/** Trace a buffer binding or buffer operation */
#define METAL_TRACE_BUFFER(CmdBuf, Type, FuncType, Idx, Off, Len, BufAddr) \
	METAL_TRACE_CMD(CmdBuf, Type, { \
		TraceEntry.Data.Buffer.BufferAddress = static_cast<uint64>(BufAddr); \
		TraceEntry.Data.Buffer.Offset = static_cast<uint32>(Off); \
		TraceEntry.Data.Buffer.Length = static_cast<uint32>(Len); \
		TraceEntry.Data.Buffer.FunctionType = static_cast<uint8>(FuncType); \
		TraceEntry.Data.Buffer.Index = static_cast<uint8>(Idx); \
	})

/** Trace a texture binding or texture operation */
#define METAL_TRACE_TEXTURE(CmdBuf, Type, InFuncType, InIdx, InUsage, InTexHandle) \
	METAL_TRACE_CMD(CmdBuf, Type, { \
		TraceEntry.Data.Texture.TextureHandle = static_cast<uint64>(InTexHandle); \
		TraceEntry.Data.Texture.FunctionType = static_cast<uint8>(InFuncType); \
		TraceEntry.Data.Texture.Index = static_cast<uint8>(InIdx); \
		TraceEntry.Data.Texture.Usage = static_cast<uint8>(InUsage); \
	})

#define METAL_TRACE_PIPELINE(CmdBuf, Type, PipelinePtr) \
	METAL_TRACE_CMD(CmdBuf, Type, { \
		TraceEntry.Data.Pipeline.PipelineHandle = reinterpret_cast<uint64>(PipelinePtr); \
	})

#define METAL_TRACE_VIEWPORT(CmdBuf, InOriginX, InOriginY, InWidth, InHeight, InNumActive) \
	METAL_TRACE_CMD(CmdBuf, SetViewport, { \
		TraceEntry.Data.Viewport.OriginX = static_cast<double>(InOriginX); \
		TraceEntry.Data.Viewport.OriginY = static_cast<double>(InOriginY); \
		TraceEntry.Data.Viewport.Width = static_cast<double>(InWidth); \
		TraceEntry.Data.Viewport.Height = static_cast<double>(InHeight); \
		TraceEntry.Data.Viewport.NumViewports = static_cast<uint32>(InNumActive); \
	})

/** Trace a buffer-to-buffer copy */
#define METAL_TRACE_COPY_BUFFER_TO_BUFFER(CmdBuf, SrcBuf, SrcOffset, DstBuf, DstOffset, InSize) \
	METAL_TRACE_CMD(CmdBuf, CopyBufferToBuffer, { \
		TraceEntry.Data.Copy.SourceHandle = static_cast<uint64>(SrcBuf); \
		TraceEntry.Data.Copy.DestHandle = static_cast<uint64>(DstBuf); \
		TraceEntry.Data.Copy.SizeX = static_cast<uint32>(InSize); \
		TraceEntry.Data.Copy.SizeY = 0; \
		TraceEntry.Data.Copy.SizeZ = 0; \
		TraceEntry.Data.Copy.SourceInfo = static_cast<uint32>(SrcOffset); \
		TraceEntry.Data.Copy.DestInfo = static_cast<uint32>(DstOffset); \
	})

/** Trace a texture-to-texture copy */
#define METAL_TRACE_COPY_TEXTURE_TO_TEXTURE(CmdBuf, SrcTex, SrcSlice, SrcLevel, DstTex, DstSlice, DstLevel, InSizeX, InSizeY, InSizeZ) \
	METAL_TRACE_CMD(CmdBuf, CopyTextureToTexture, { \
		TraceEntry.Data.Copy.SourceHandle = static_cast<uint64>(SrcTex); \
		TraceEntry.Data.Copy.DestHandle = static_cast<uint64>(DstTex); \
		TraceEntry.Data.Copy.SizeX = static_cast<uint32>(InSizeX); \
		TraceEntry.Data.Copy.SizeY = static_cast<uint32>(InSizeY); \
		TraceEntry.Data.Copy.SizeZ = static_cast<uint32>(InSizeZ); \
		TraceEntry.Data.Copy.SourceInfo = (static_cast<uint32>(SrcSlice) << 16) | static_cast<uint32>(SrcLevel); \
		TraceEntry.Data.Copy.DestInfo = (static_cast<uint32>(DstSlice) << 16) | static_cast<uint32>(DstLevel); \
	})

/** Trace a buffer-to-texture copy */
#define METAL_TRACE_COPY_BUFFER_TO_TEXTURE(CmdBuf, SrcBuf, SrcOffset, DstTex, DstSlice, DstLevel, InSizeX, InSizeY, InSizeZ) \
	METAL_TRACE_CMD(CmdBuf, CopyBufferToTexture, { \
		TraceEntry.Data.Copy.SourceHandle = static_cast<uint64>(SrcBuf); \
		TraceEntry.Data.Copy.DestHandle = static_cast<uint64>(DstTex); \
		TraceEntry.Data.Copy.SizeX = static_cast<uint32>(InSizeX); \
		TraceEntry.Data.Copy.SizeY = static_cast<uint32>(InSizeY); \
		TraceEntry.Data.Copy.SizeZ = static_cast<uint32>(InSizeZ); \
		TraceEntry.Data.Copy.SourceInfo = static_cast<uint32>(SrcOffset); \
		TraceEntry.Data.Copy.DestInfo = (static_cast<uint32>(DstSlice) << 16) | static_cast<uint32>(DstLevel); \
	})

/** Trace a texture-to-buffer copy */
#define METAL_TRACE_COPY_TEXTURE_TO_BUFFER(CmdBuf, SrcTex, SrcSlice, SrcLevel, DstBuf, DstOffset, InSizeX, InSizeY, InSizeZ) \
	METAL_TRACE_CMD(CmdBuf, CopyTextureToBuffer, { \
		TraceEntry.Data.Copy.SourceHandle = static_cast<uint64>(SrcTex); \
		TraceEntry.Data.Copy.DestHandle = static_cast<uint64>(DstBuf); \
		TraceEntry.Data.Copy.SizeX = static_cast<uint32>(InSizeX); \
		TraceEntry.Data.Copy.SizeY = static_cast<uint32>(InSizeY); \
		TraceEntry.Data.Copy.SizeZ = static_cast<uint32>(InSizeZ); \
		TraceEntry.Data.Copy.SourceInfo = (static_cast<uint32>(SrcSlice) << 16) | static_cast<uint32>(SrcLevel); \
		TraceEntry.Data.Copy.DestInfo = static_cast<uint32>(DstOffset); \
	})

#define METAL_TRACE_DEBUG_GROUP(CmdBuf, Type, CStr) \
	METAL_TRACE_CMD(CmdBuf, Type, { \
		if ((CStr) != nullptr) { \
			FCStringAnsi::Strncpy(TraceEntry.Data.DebugString, CStr, sizeof(TraceEntry.Data.DebugString) - 1); \
		} \
	})

/** Trace a barrier after encoder stages (IntraPass barrier, Metal 4) */
#define METAL_TRACE_BARRIER_ENCODER_STAGES(CmdBuf, InAfterStages, InBeforeStages, InVisibility) \
	METAL_TRACE_CMD(CmdBuf, BarrierAfterEncoderStages, { \
		TraceEntry.Data.Barrier.AfterStages = static_cast<uint32>(InAfterStages); \
		TraceEntry.Data.Barrier.BeforeStages = static_cast<uint32>(InBeforeStages); \
		TraceEntry.Data.Barrier.Visibility = static_cast<uint32>(InVisibility); \
	})

/** Trace a barrier after queue stages (Consumer barrier, Metal 4) */
#define METAL_TRACE_BARRIER_QUEUE_STAGES(CmdBuf, InAfterStages, InBeforeStages, InVisibility) \
	METAL_TRACE_CMD(CmdBuf, BarrierAfterQueueStages, { \
		TraceEntry.Data.Barrier.AfterStages = static_cast<uint32>(InAfterStages); \
		TraceEntry.Data.Barrier.BeforeStages = static_cast<uint32>(InBeforeStages); \
		TraceEntry.Data.Barrier.Visibility = static_cast<uint32>(InVisibility); \
	})

/** Trace a barrier after stages (Producer barrier, Metal 4) — producer intra-encoder, consumer queue-wide */
#define METAL_TRACE_BARRIER_STAGES(CmdBuf, InAfterStages, InBeforeQueueStages, InVisibility) \
	METAL_TRACE_CMD(CmdBuf, BarrierAfterStages, { \
		TraceEntry.Data.Barrier.AfterStages = static_cast<uint32>(InAfterStages); \
		TraceEntry.Data.Barrier.BeforeStages = static_cast<uint32>(InBeforeQueueStages); \
		TraceEntry.Data.Barrier.Visibility = static_cast<uint32>(InVisibility); \
	})

#define METAL_TRACE_BEGIN_ENCODER(CmdBuf, EncType, ...) \
	if (GMetalCommandTracingEnabled && (CmdBuf) != nullptr) { \
		(CmdBuf)->TraceBeginEncoder(EMetalTraceEncoderType::EncType, ##__VA_ARGS__); \
	}

#define METAL_TRACE_END_ENCODER(CmdBuf) \
	if (GMetalCommandTracingEnabled && (CmdBuf) != nullptr) { \
		(CmdBuf)->TraceEndEncoder(); \
	}

#else // !METAL_DEBUG_OPTIONS

// No-op versions for non-debug builds
#define METAL_TRACE_CMD(CmdBuf, Type, SetupCode)
#define METAL_TRACE_CMD_SIMPLE(CmdBuf, Type)
#define METAL_TRACE_DRAW(CmdBuf, Type, PrimType, VertCount, InstCount, BaseVert, FirstInst)
#define METAL_TRACE_DISPATCH(CmdBuf, Type, X, Y, Z)
#define METAL_TRACE_BUFFER(CmdBuf, Type, FuncType, Idx, Off, Len, BufAddr)
#define METAL_TRACE_TEXTURE(CmdBuf, Type, InFuncType, InIdx, InUsage, InTexHandle)
#define METAL_TRACE_PIPELINE(CmdBuf, Type, PipelinePtr)
#define METAL_TRACE_VIEWPORT(CmdBuf, InOriginX, InOriginY, InWidth, InHeight, InNumActive)
#define METAL_TRACE_COPY_BUFFER_TO_BUFFER(CmdBuf, SrcBuf, SrcOffset, DstBuf, DstOffset, InSize)
#define METAL_TRACE_COPY_TEXTURE_TO_TEXTURE(CmdBuf, SrcTex, SrcSlice, SrcLevel, DstTex, DstSlice, DstLevel, InSizeX, InSizeY, InSizeZ)
#define METAL_TRACE_COPY_BUFFER_TO_TEXTURE(CmdBuf, SrcBuf, SrcOffset, DstTex, DstSlice, DstLevel, InSizeX, InSizeY, InSizeZ)
#define METAL_TRACE_COPY_TEXTURE_TO_BUFFER(CmdBuf, SrcTex, SrcSlice, SrcLevel, DstBuf, DstOffset, InSizeX, InSizeY, InSizeZ)
#define METAL_TRACE_DEBUG_GROUP(CmdBuf, Type, CStr)
#define METAL_TRACE_BARRIER_ENCODER_STAGES(CmdBuf, InBeforeStages, InAfterStages, InVisibility)
#define METAL_TRACE_BARRIER_QUEUE_STAGES(CmdBuf, InBeforeStages, InAfterStages, InVisibility)
#define METAL_TRACE_BARRIER_STAGES(CmdBuf, InAfterStages, InBeforeQueueStages, InVisibility)
#define METAL_TRACE_BEGIN_ENCODER(CmdBuf, EncType, ...)
#define METAL_TRACE_END_ENCODER(CmdBuf)

#endif // METAL_DEBUG_OPTIONS
