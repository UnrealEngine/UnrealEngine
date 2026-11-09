// Copyright Epic Games, Inc. All Rights Reserved.
// Staging buffers, fences and surface reads.

#include "WebGPUReadback.h"
#include "RHICommandList.h"
#include "RHITextureUtils.h"
#include "WebGPUStats.h"
#include "HAL/IConsoleManager.h"

#include "Math/PackedVector.h"
using namespace UE::WebGPU;

namespace
{
	TAutoConsoleVariable<int32> CVarFenceWaitDrain(
		TEXT("r.WebGPU.FenceWaitDrain"), 0,
		TEXT("0 (default): a GPU fence wait waits for the work submitted up to that fence (its own work-done callback).\n")
		TEXT("1: the wait drains the queue (RHIBlockUntilGPUIdle) instead, submitting and waiting for everything recorded since, as\n")
		TEXT("before. In both modes a recorded write is flushed first and a fence with nothing outstanding returns at once."),
		ECVF_Default);
}

void FWebGPUCommandContext::RHICopyToStagingBuffer(FRHIBuffer* SourceBuffer, FRHIStagingBuffer* DestinationStagingBuffer, uint32 Offset, uint32 NumBytes)
{
	const uint32 Generation = static_cast<FWebGPUStagingBuffer*>(DestinationStagingBuffer)->IssuedGeneration.fetch_add(1) + 1;
	GWebGPUExecutor.Enqueue([this, Source = TRefCountPtr<FRHIBuffer>(SourceBuffer), Staging = TRefCountPtr<FRHIStagingBuffer>(DestinationStagingBuffer), Offset, NumBytes, Generation]()
	{
		FWebGPUStagingBuffer* Dest = static_cast<FWebGPUStagingBuffer*>(Staging.GetReference());
		const uint64 Bytes = Align(uint64(NumBytes), uint64(4));
		if (!Dest->Buffer || Dest->Size < Bytes || Dest->bMapPending)
		{
			// A buffer still mapping cannot take a copy: a new one; the pending map's callback releases the old
			if (Dest->Buffer && !Dest->bMapPending)
			{
				WebGPUDeferDestroy(Dest->Buffer);
			}
			Dest->bMapPending = false;
			WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
			Desc.size = Bytes;
			Desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
			Dest->Buffer = wgpuDeviceCreateBuffer(GWebGPU.Device, &Desc);
			Dest->Size = Bytes;
		}
		EndPassIfOpen();
		EnsureEncoder();
		// typed UAV writes of narrow formats not yet in the packed bytes (a pixel shader's) reach the readback
		if (WebGPUHasTwinWrites())
		{
			WebGPUPackTwinWrites(Exec().Encoder);
		}
		// Copies need 4-byte aligned offsets: UE's staging readbacks start at 0 or at element boundaries. A volatile buffer is a
		// range of the arena from ArenaOffset
		const FWebGPUBuffer* From = static_cast<FWebGPUBuffer*>(Source.GetReference());
		wgpuCommandEncoderCopyBufferToBuffer(Exec().Encoder, From->Buffer, (Offset & ~3u) + From->ArenaOffset, Dest->Buffer, 0, Bytes);
		FSubmitStats::Add(EStat::StagingCopies);   // Each one submits and maps at once
		// Submit now and map at once: the data is in Contents by the time UE's fence for this copy reports ready
		SubmitPending();
		struct FMapRequest { TRefCountPtr<FRHIStagingBuffer> Keep; WGPUBuffer Buffer; uint64 Size; uint32 Generation; };
		FMapRequest* Request = new FMapRequest{ Staging, Dest->Buffer, Dest->Size, Generation };
		Dest->bMapPending = true;
		GWebGPUExecutor.BeginAsync(); // native Dawn: the executor polls ProcessEvents while this map is pending
		WGPUBufferMapCallbackInfo Callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
		Callback.mode = WGPUCallbackMode_AllowSpontaneous;
		Callback.userdata1 = Request;
		Callback.callback = [](WGPUMapAsyncStatus Status, WGPUStringView, void* User1, void*)
		{
			FMapRequest* Map = static_cast<FMapRequest*>(User1);
			FWebGPUStagingBuffer* Owner = static_cast<FWebGPUStagingBuffer*>(Map->Keep.GetReference());
			// ReadMappedRange copies the mapping straight into Contents (the web bindings' GetConstMappedRange would first copy
			// it into a second heap block). As before, Contents changes only after a successful map; a read that fails then
			// leaves the bytes it was resized to zeroed, not uninitialized; no log line
			if (Status == WGPUMapAsyncStatus_Success)
			{
				Owner->Contents.SetNumUninitialized(int32(Map->Size));
				if (wgpuBufferReadMappedRange(Map->Buffer, 0, Owner->Contents.GetData(), size_t(Map->Size)) != WGPUStatus_Success)
				{
					FMemory::Memzero(Owner->Contents.GetData(), Owner->Contents.Num());
				}
			}
			if (Status == WGPUMapAsyncStatus_Success)
			{
				wgpuBufferUnmap(Map->Buffer);
			}
			if (Owner->Buffer == Map->Buffer)
			{
				Owner->bMapPending = false;
			}
			else
			{
				WebGPUDeferDestroy(Map->Buffer); // replaced while it mapped
			}
			uint32 Ready = Owner->ReadyGeneration.load();
			while (Ready < Map->Generation && !Owner->ReadyGeneration.compare_exchange_weak(Ready, Map->Generation)) {}
			delete Map;
			GWebGPUExecutor.EndAsync();
		};
		wgpuBufferMapAsync(Dest->Buffer, WGPUMapMode_Read, 0, Dest->Size, Callback);
	});
}

void FWebGPUCommandContext::RHIWriteGPUFence(FRHIGPUFence* FenceRHI)
{
	// Signalled when the queue has finished everything submitted up to this point (the recorded commands are submitted here)
	FWebGPUGPUFence* Fence = static_cast<FWebGPUGPUFence*>(FenceRHI);
	const uint64 Serial = ++Fence->Issued;   // unsignalled until this write's own callback (an earlier write's cannot signal it)
	Fence->Written = Serial;
	GWebGPUExecutor.Enqueue([this, Keep = TRefCountPtr<FRHIGPUFence>(FenceRHI), Serial]()
	{
		SubmitPending();
		// FWebGPUGPUFence::Wait polls for this callback: native Dawn delivers it only while the executor pumps events
		GWebGPUExecutor.BeginAsync();
		struct FFenceWrite { TRefCountPtr<FRHIGPUFence> Fence; uint64 Serial; };
		WGPUQueueWorkDoneCallbackInfo Callback = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
		Callback.mode = WGPUCallbackMode_AllowSpontaneous;
		Callback.userdata1 = new FFenceWrite{ Keep, Serial };
		Callback.callback = [](WGPUQueueWorkDoneStatus, WGPUStringView, void* User1, void*)
		{
			FFenceWrite* Held = static_cast<FFenceWrite*>(User1);
			std::atomic<uint64>& Done = static_cast<FWebGPUGPUFence*>(Held->Fence.GetReference())->Done;
			uint64 Seen = Done.load();
			while (Seen < Held->Serial && !Done.compare_exchange_weak(Seen, Held->Serial)) {}
			delete Held;
			GWebGPUExecutor.EndAsync();
		};
		wgpuQueueOnSubmittedWorkDone(GWebGPU.Queue, Callback);
	});
}

FWebGPUStagingBuffer::~FWebGPUStagingBuffer()
{
	if (WGPUBuffer Handle = Buffer)
	{
		GWebGPUExecutor.Enqueue([Handle]() { WebGPUDeferDestroy(Handle); });
	}
}

void* FWebGPUStagingBuffer::Lock(uint32 Offset, uint32 NumBytes)
{
	return static_cast<FWebGPUDynamicRHI*>(GDynamicRHI)->RHILockStagingBuffer(this, nullptr, Offset, NumBytes);
}

void* FWebGPUDynamicRHI::RHILockStagingBuffer(FRHIStagingBuffer* StagingBufferRHI, FRHIGPUFence* Fence, uint32 Offset, uint32 SizeRHI)
{
	// The copy's map started when the copy was submitted (RHICopyToStagingBuffer): wait only for what has not landed yet
	FWebGPUStagingBuffer* Staging = static_cast<FWebGPUStagingBuffer*>(StagingBufferRHI);
	const uint32 Wanted = Staging->IssuedGeneration.load();
	if (Staging->ReadyGeneration.load() < Wanted)
	{
		Context->Flush();
		FWebGPUScopedWait Timed(EWebGPUWait::StagingLock);
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (Staging->ReadyGeneration.load() < Wanted && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::SleepNoStats(0.0002f);
		}
	}
	if (Staging->Contents.Num() < int32(Offset + SizeRHI))
	{
		Staging->Contents.SetNumZeroed(int32(Offset + SizeRHI));
	}
	return Staging->Contents.GetData() + Offset;
}

// ----------------------------------------------------------------------------------------------------------------------
// Readback: copy to a MAP_READ buffer with 256-byte rows, map, copy out on the callback, wake the caller

uint32 UE::WebGPU::WebGPUStoredBlockBytes(EPixelFormat Format)
{
	const FWebGPUFormatInfo& Stored = WebGPUGetFormat(Format);
	const uint32 Bytes = GPixelFormats[Format].BlockBytes;
	return Stored.bA8AsRGBA ? 4u : (Stored.bUnorm16AsFloat || Stored.bSnorm16AsFloat) ? Bytes * 2u : Bytes;
}

void UE::WebGPU::WebGPUStoredToTexels(EPixelFormat Format, const uint8* Stored, uint8* Out, uint32 NumBlocks)
{
	const FWebGPUFormatInfo& Info = WebGPUGetFormat(Format);
	const uint32 Values = NumBlocks * GPixelFormats[Format].BlockBytes / 2;   // 16-bit components of the converted formats
	auto Put16 = [Out](uint32 Index, uint16 Value) { FMemory::Memcpy(Out + Index * 2, &Value, 2); };
	if (Info.bA8AsRGBA)
	{
		for (uint32 Index = 0; Index < NumBlocks; ++Index) { Out[Index] = Stored[Index * 4 + 3]; }
	}
	else if (Info.bUnorm16AsFloat || Info.bSnorm16AsFloat)
	{
		for (uint32 Index = 0; Index < Values; ++Index)
		{
			float Value;
			FMemory::Memcpy(&Value, Stored + Index * 4, 4);
			Put16(Index, Info.bSnorm16AsFloat ? uint16(int16(FMath::RoundToInt(FMath::Clamp(Value, -1.0f, 1.0f) * 32767.0f)))
				: uint16(FMath::RoundToInt(FMath::Clamp(Value, 0.0f, 1.0f) * 65535.0f)));
		}
	}
	else if (Info.bUnorm16AsHalf || Info.bSnorm16AsHalf)
	{
		for (uint32 Index = 0; Index < Values; ++Index)
		{
			FFloat16 Half;
			FMemory::Memcpy(&Half.Encoded, Stored + Index * 2, 2);
			Put16(Index, Info.bSnorm16AsHalf ? uint16(int16(FMath::RoundToInt(FMath::Clamp(Half.GetFloat(), -1.0f, 1.0f) * 32767.0f)))
				: uint16(FMath::RoundToInt(FMath::Clamp(Half.GetFloat(), 0.0f, 1.0f) * 65535.0f)));
		}
	}
	else
	{
		FMemory::Memcpy(Out, Stored, uint64(NumBlocks) * GPixelFormats[Format].BlockBytes);
	}
}

bool UE::WebGPU::WebGPUReadStoredRows(WGPUBuffer Mapped, EPixelFormat Format, uint32 Rows, uint32 Columns, uint32 Pitch, uint8* OutTight, uint32 TightPitch)
{
	// Reads stay inside the mapping and never overlap (WebGPU refuses a range that overlaps one it already returned): each
	// starts at a multiple of 8 (Pitch and the chunk size are multiples of 256) and is a multiple of 4 long, rounded up into
	// the row's padding
	const FWebGPUFormatInfo& Info = WebGPUGetFormat(Format);
	const bool bConvert = Info.bA8AsRGBA || Info.bUnorm16AsFloat || Info.bSnorm16AsFloat || Info.bUnorm16AsHalf || Info.bSnorm16AsHalf;
	const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;
	if (!bConvert && TightPitch % 4 == 0)
	{
		if (TightPitch == Pitch)
		{
			return wgpuBufferReadMappedRange(Mapped, 0, OutTight, size_t(Pitch) * Rows) == WGPUStatus_Success;
		}
		for (uint32 Row = 0; Row < Rows; ++Row)
		{
			if (wgpuBufferReadMappedRange(Mapped, size_t(Row) * Pitch, OutTight + uint64(Row) * TightPitch, TightPitch) != WGPUStatus_Success)
			{
				return false;
			}
		}
		return true;
	}
	alignas(16) uint8 Chunk[4096];
	const uint32 StoredBytes = WebGPUStoredBlockBytes(Format);   // 1 to 16, so whole blocks fill a chunk
	const uint32 ChunkBlocks = uint32(sizeof(Chunk)) / StoredBytes;
	for (uint32 Row = 0; Row < Rows; ++Row)
	{
		for (uint32 First = 0; First < Columns; First += ChunkBlocks)
		{
			const uint32 Blocks = FMath::Min(ChunkBlocks, Columns - First);
			const size_t Offset = size_t(Row) * Pitch + size_t(First) * StoredBytes;
			if (wgpuBufferReadMappedRange(Mapped, Offset, Chunk, Align(size_t(Blocks) * StoredBytes, size_t(4))) != WGPUStatus_Success)
			{
				return false;
			}
			uint8* Out = OutTight + uint64(Row) * TightPitch + uint64(First) * BlockBytes;
			if (bConvert)
			{
				WebGPUStoredToTexels(Format, Chunk, Out, Blocks);
			}
			else
			{
				FMemory::Memcpy(Out, Chunk, size_t(Blocks) * BlockBytes);
			}
		}
	}
	return true;
}

void FWebGPUDynamicRHI::ReadTextureRegion(FWebGPUTexture* Texture, FIntRect Rect, uint32 MipIndex, uint32 ArraySlice, TArray<uint8>& OutBytes, uint32& OutBytesPerPixel, uint32 Depth)
{
	Context->Flush();
	const FPixelFormatInfo& Info = GPixelFormats[Texture->GetDesc().Format];
	OutBytesPerPixel = Info.BlockBytes;
	const uint32 Width = Rect.Width(), Height = Rect.Height();
	const uint32 Columns = FMath::DivideAndRoundUp<uint32>(Width, Info.BlockSizeX);
	// a 3D texture's depth slices one after another (a staging surface of a volume readback holds them all)
	const uint32 Rows = FMath::DivideAndRoundUp<uint32>(Height, Info.BlockSizeY), Images = FMath::Max(Depth, 1u);
	const uint32 TightPitch = Columns * Info.BlockBytes;
	// the copy's rows as the WebGPU texture stores them (A8 as RGBA8, unorm16 as 32-bit floats), converted back to UE's below
	const uint32 Pitch = Align(Columns * WebGPUStoredBlockBytes(Texture->GetDesc().Format), 256u);
	OutBytes.SetNumZeroed(int32(uint64(TightPitch) * Rows * Images));
	FEvent* Done = FPlatformProcess::GetSynchEventFromPool(true);
	uint8* Out = OutBytes.GetData();
	GWebGPUExecutor.BeginAsync();
	GWebGPUExecutor.Enqueue([Keep = TRefCountPtr<FWebGPUTexture>(Texture), Rect, MipIndex, ArraySlice, Width, Height, Rows, Images, Columns, TightPitch, Pitch, Out, Done]()
	{
		WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		Desc.size = uint64(Pitch) * Rows * Images;
		Desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
		WGPUBuffer Staging = wgpuDeviceCreateBuffer(GWebGPU.Device, &Desc);
		WGPUCommandEncoder Encoder = wgpuDeviceCreateCommandEncoder(GWebGPU.Device, nullptr);
		WGPUTexelCopyTextureInfo Source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
		Source.texture = Keep->GetTexture();
		Source.mipLevel = MipIndex;
		Source.origin = { uint32(Rect.Min.X), uint32(Rect.Min.Y), ArraySlice };
		WGPUTexelCopyBufferInfo Destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
		Destination.buffer = Staging;
		Destination.layout.bytesPerRow = Pitch;
		Destination.layout.rowsPerImage = Rows;
		const FPixelFormatInfo& Format = GPixelFormats[Keep->GetDesc().Format];
		WGPUExtent3D Extent = { uint32(AlignArbitrary(Width, Format.BlockSizeX)), uint32(AlignArbitrary(Height, Format.BlockSizeY)), Images };
		wgpuCommandEncoderCopyTextureToBuffer(Encoder, &Source, &Destination, &Extent);
		WGPUCommandBuffer Commands = wgpuCommandEncoderFinish(Encoder, nullptr);
		wgpuQueueSubmit(GWebGPU.Queue, 1, &Commands);
		wgpuCommandBufferRelease(Commands);
		wgpuCommandEncoderRelease(Encoder);
		struct FMapRequest { WGPUBuffer Staging; uint8* Out; uint32 Rows; uint32 TightPitch; uint32 Pitch; FEvent* Done; uint32 Columns; EPixelFormat Format; };
		FMapRequest* Request = new FMapRequest{ Staging, Out, Rows * Images, TightPitch, Pitch, Done, Columns, Keep->GetDesc().Format };
		WGPUBufferMapCallbackInfo Callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
		Callback.mode = WGPUCallbackMode_AllowSpontaneous;
		Callback.userdata1 = Request;
		Callback.callback = [](WGPUMapAsyncStatus Status, WGPUStringView Message, void* User1, void*)
		{
			FMapRequest* Map = static_cast<FMapRequest*>(User1);
			if (Status == WGPUMapAsyncStatus_Success)
			{
				// Read without the bindings' wasm-heap copy of the mapping; a failed read leaves the whole output zeroed (rows already
				// read included), no log line
				if (!WebGPUReadStoredRows(Map->Staging, Map->Format, Map->Rows, Map->Columns, Map->Pitch, Map->Out, Map->TightPitch))
				{
					FMemory::Memzero(Map->Out, uint64(Map->TightPitch) * Map->Rows);
				}
				wgpuBufferUnmap(Map->Staging);
			}
			else
			{
				UE_LOGF(LogWebGPU, Error, "Readback map failed (%d): %ls", int32(Status), *WebGPUToString(Message));
			}
			// destroyed, not only released: a released map-read buffer keeps its mapping memory until a garbage collection
			WebGPUDeferDestroy(Map->Staging);
			Map->Done->Trigger();
			delete Map;
		};
		wgpuBufferMapAsync(Staging, WGPUMapMode_Read, 0, uint64(Pitch) * Rows * Images, Callback);
	});
	{
		FWebGPUScopedWait Timed(EWebGPUWait::ReadSurface);
		Done->Wait();
	}
	GWebGPUExecutor.EndAsync();
	FPlatformProcess::ReturnSynchEventToPool(Done);
}

void FWebGPUDynamicRHI::RHIReadSurfaceData(FRHITexture* TextureRHI, FIntRect Rect, TArray<FColor>& OutData, FReadSurfaceDataFlags InFlags)
{
	FWebGPUTexture* Texture = static_cast<FWebGPUTexture*>(TextureRHI);
	TArray<uint8> Bytes;
	uint32 BytesPerPixel = 0;
	ReadTextureRegion(Texture, Rect, InFlags.GetMip(), InFlags.GetArrayIndex(), Bytes, BytesPerPixel);
	const int32 Count = Rect.Width() * Rect.Height();
	OutData.SetNumUninitialized(Count);
	const EPixelFormat Format = Texture->GetDesc().Format;
	const bool bBackBufferBGRA = Texture->bIsBackBuffer && Texture->Viewport && Texture->Viewport->SurfaceFormat == WGPUTextureFormat_BGRA8Unorm;
	// The back buffer is PF_B8G8R8A8 to UE whatever the surface's format; an rgba8unorm surface (the browser's
	// preferred format on Linux) reads back in RGBA order
	const bool bBackBufferRGBA = Texture->bIsBackBuffer && Texture->Viewport && Texture->Viewport->SurfaceFormat == WGPUTextureFormat_RGBA8Unorm;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const uint8* Pixel = Bytes.GetData() + uint64(Index) * BytesPerPixel;
		FColor& Color = OutData[Index];
		if ((Format == PF_B8G8R8A8 && !bBackBufferRGBA) || bBackBufferBGRA)
		{
			Color = FColor(Pixel[2], Pixel[1], Pixel[0], Pixel[3]);
		}
		else if (Format == PF_R8G8B8A8)
		{
			Color = FColor(Pixel[0], Pixel[1], Pixel[2], Pixel[3]);
		}
		else if (Format == PF_FloatRGBA)
		{
			const FFloat16Color* Half = reinterpret_cast<const FFloat16Color*>(Pixel);
			Color = FLinearColor(Half->R.GetFloat(), Half->G.GetFloat(), Half->B.GetFloat(), Half->A.GetFloat()).ToFColor(false);
		}
		else if (Format == PF_A2B10G10R10)
		{
			// the mobile tier's scene colour (rgb10a2unorm: R in the low 10 bits) was copied byte by byte,
			// so every mobile EngineTest screenshot showed contour rings (G = 4R mod 256)
			uint32 Packed;
			FMemory::Memcpy(&Packed, Pixel, sizeof(Packed));
			auto To8 = [](uint32 Value) { return uint8((Value * 255 + 511) / 1023); };
			Color = FColor(To8(Packed & 1023), To8((Packed >> 10) & 1023), To8((Packed >> 20) & 1023), uint8((Packed >> 30) * 85));
		}
		else if (Format == PF_FloatR11G11B10 || (Format == PF_FloatRGB && GWebGPU.bSM5))
		{
			// rg11b10ufloat (PF_FloatRGB is stored as it on the desktop tier, WebGPUFormats.cpp)
			FFloat3Packed Packed;
			FMemory::Memcpy(&Packed, Pixel, sizeof(uint32));
			Color = Packed.ToLinearColor().ToFColor(false);
		}
		else if (BytesPerPixel == 1)
		{
			Color = FColor(Pixel[0], Pixel[0], Pixel[0], 255);
		}
		else
		{
			Color = FColor(Pixel[0], BytesPerPixel > 1 ? Pixel[1] : 0, BytesPerPixel > 2 ? Pixel[2] : 0, BytesPerPixel > 3 ? Pixel[3] : 255);
		}
	}
}

void FWebGPUDynamicRHI::RHIReadSurfaceFloatData(FRHITexture* TextureRHI, FIntRect Rect, TArray<FFloat16Color>& OutData, ECubeFace CubeFace, int32 ArrayIndex, int32 MipIndex)
{
	FWebGPUTexture* Texture = static_cast<FWebGPUTexture*>(TextureRHI);
	TArray<uint8> Bytes;
	uint32 BytesPerPixel = 0;
	ReadTextureRegion(Texture, Rect, MipIndex, uint32(ArrayIndex * (Texture->GetDesc().IsTextureCube() ? 6 : 1) + CubeFace), Bytes, BytesPerPixel);
	const int32 Count = Rect.Width() * Rect.Height();
	OutData.SetNumZeroed(Count);
	if (BytesPerPixel == sizeof(FFloat16Color))
	{
		FMemory::Memcpy(OutData.GetData(), Bytes.GetData(), Count * sizeof(FFloat16Color));
	}
}

// ----------------------------------------------------------------------------------------------------------------------
// Fences and staging surfaces

void FWebGPUGPUFence::Wait(FRHICommandListImmediate& RHICmdList, FRHIGPUMask GPUMask) const
{
	// a write still recorded in the command list has no serial or work-done callback yet: execute it first
	if (NumPendingWriteCommands.GetValue() != 0)
	{
		RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
	}
	// The write to wait for is the latest one when the wait starts (this RHI translates on the render thread, so after the flush
	// every recorded write has its serial); later Clears or writes do not move it. Below Issued, only Clears came since it and
	// nothing outstanding can signal the fence.
	const uint64 Target = Written.load();
	if (Target < Issued.load() || Done.load() >= Target)
	{
		return;
	}
	if (CVarFenceWaitDrain.GetValueOnAnyThread() == 0)
	{
		// The fence's work-done callback covers the work submitted up to the fence (RHIWriteGPUFence submits it), so wait for that
		// alone; the executor runs the callback while this thread waits. A queue drain (RHIBlockUntilGPUIdle) also submitted and
		// waited for everything recorded since: the mobile renderer's occlusion feedback, reading a frame three back, then waited
		// for the frame being recorded too, about 90 ms every third frame.
		FWebGPUScopedWait Timed(EWebGPUWait::FenceWait);
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (Done.load() < Target && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::SleepNoStats(0.001f);   // 1 ms: shorter sleeps spin on some platforms
		}
	}
	while (Done.load() < Target)
	{
		GWebGPURHI->RHIBlockUntilGPUIdle();
	}
}

FGPUFenceRHIRef FWebGPUDynamicRHI::RHICreateGPUFence(const FName& Name)
{
	return new FWebGPUGPUFence(Name);
}

void FWebGPUDynamicRHI::RHIMapStagingSurface(FRHITexture* TextureRHI, FRHIGPUFence* Fence, void*& OutData, int32& OutWidth, int32& OutHeight, uint32 GPUIndex)
{
	FWebGPUTexture* Texture = static_cast<FWebGPUTexture*>(TextureRHI);
	TArray<uint8> Bytes;
	uint32 BytesPerPixel = 0;
	if (const uint32 Wanted = Texture->ReadbackIssued.load())
	{
		// Its copy was mapped when submitted (RHICopyTexture); wait only for what has not landed yet
		if (Texture->ReadbackReady.load() < Wanted)
		{
			Context->Flush();
			FWebGPUScopedWait Timed(EWebGPUWait::StagingLock);
			const double Deadline = FPlatformTime::Seconds() + 10.0;
			while (Texture->ReadbackReady.load() < Wanted && FPlatformTime::Seconds() < Deadline)
			{
				FPlatformProcess::SleepNoStats(0.0002f);
			}
		}
		Bytes = Texture->ReadbackBytes;
	}
	else
	{
		// a volume staging surface (FRHIGPUTextureReadback of a 3D texture) maps every depth slice, BufferHeight rows apart
		ReadTextureRegion(Texture, FIntRect(0, 0, Texture->GetDesc().Extent.X, Texture->GetDesc().Extent.Y), 0, 0, Bytes, BytesPerPixel,
			Texture->GetDesc().IsTexture3D() ? uint32(Texture->GetDesc().Depth) : 1u);
	}
	OutWidth = Texture->GetDesc().Extent.X;
	OutHeight = Texture->GetDesc().Extent.Y;
	FScopeLock Lock(&LocksSection);
	TArray<uint8>& Stored = StagingMaps.Add(TextureRHI, MoveTemp(Bytes));
	OutData = Stored.GetData();
}

void FWebGPUDynamicRHI::RHIUnmapStagingSurface(FRHITexture* TextureRHI, uint32 GPUIndex)
{
	FScopeLock Lock(&LocksSection);
	StagingMaps.Remove(TextureRHI);
}
