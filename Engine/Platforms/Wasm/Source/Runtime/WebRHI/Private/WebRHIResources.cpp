// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHIResources.h"
#include "WebRHIQueue.h"
#include "WebRHIViewport.h"
#include "Algo/BinarySearch.h"
#include "HAL/IConsoleManager.h"
#include "RHICoreStats.h"
#include "RHITextureUtils.h"
#include "RHIUniformBufferLayoutInitializer.h"
#include "RHIUtilities.h"
#include "ShaderParameterStruct.h"

struct FWebPoolChunk
{
	struct FRange
	{
		uint64 Offset = 0;
		uint64 Size = 0;
	};

	WGPUBuffer Handle = nullptr;
	uint64 Size = 0;
	uint64 Used = 0;
	// Bytes below this have held data, so a buffer placed there that must read zero is cleared
	uint64 Touched = 0;
	uint32 NumBuffers = 0;
	EWebPoolClass Class = EWebPoolClass::None;
	// Sorted by offset, adjacent ranges merged
	TArray<FRange> Free;
};

namespace UE::WebRHI
{
	static TAutoConsoleVariable<int32> CVarBufferPoolBudgetMB(
		TEXT("WebRHI.BufferPoolBudgetMB"),
		1024,
		TEXT("Most memory in MB the read-only buffer pool takes; buffers past it get their own GPU buffer."),
		ECVF_Default);

	// Buffers the shaders only read, packed into shared chunks so that gather heaps can reach several of them through one
	// binding. Never written by the GPU, so a chunk bound read-only next to other bindings stays one usage scope. Executor thread only.
	class FBufferPool
	{
	public:
		static constexpr uint64 ChunkSize = 32ull << 20;
		static constexpr uint64 MaxPooledSize = ChunkSize / 4;
		static constexpr uint64 Alignment = 256;

		bool Allocate(FWebGpuBuffer* Buffer, EWebPoolClass Class, bool bZeroed)
		{
			const uint64 Size = Align(Buffer->Size, Alignment);
			if (bShutdown || Size > MaxPooledSize)
			{
				Dedicated += bShutdown ? 0 : 1;
				return false;
			}
			FWebPoolChunk* Best = nullptr;
			int32 BestRange = INDEX_NONE;
			uint64 BestUsed = 0;
			for (FWebPoolChunk* Chunk : Chunks)
			{
				if (Chunk->Class != Class || (BestRange != INDEX_NONE && Chunk->Used <= BestUsed))
				{
					continue;
				}
				const int32 Range = FindRange(*Chunk, Size);
				if (Range != INDEX_NONE)
				{
					Best = Chunk;
					BestRange = Range;
					BestUsed = Chunk->Used;
				}
			}
			if (!Best)
			{
				const uint64 Budget = uint64(FMath::Max(CVarBufferPoolBudgetMB.GetValueOnAnyThread(), 0)) << 20;
				if (uint64(Chunks.Num() + 1) * ChunkSize > Budget)
				{
					if (OverBudget++ == 0)
					{
						UE_LOGF(LogWebRHI, Warning, "WebRHI: the read-only buffer pool reached WebRHI.BufferPoolBudgetMB (%d); further buffers get their own GPU buffer, which a gather heap cannot share", CVarBufferPoolBudgetMB.GetValueOnAnyThread());
					}
					return false;
				}
				Best = CreateChunk(Class);
				BestRange = 0;
			}

			FWebPoolChunk::FRange& Range = Best->Free[BestRange];
			const uint64 Offset = Range.Offset;
			Range.Offset += Size;
			Range.Size -= Size;
			if (Range.Size == 0)
			{
				Best->Free.RemoveAt(BestRange);
			}
			Best->Used += Size;
			++Best->NumBuffers;
			if (bZeroed && Offset < Best->Touched)
			{
				const uint64 Dirty = FMath::Min(Size, Best->Touched - Offset);
				if (uint64(Zeros.Num()) < Dirty)
				{
					Zeros.SetNumZeroed(int64(Dirty));
				}
				wgpuQueueWriteBuffer(GetDevice().Queue, Best->Handle, Offset, Zeros.GetData(), Dirty);
				CountUpload(EWebUploadSource::PoolZeroFill, Dirty);
			}
			Best->Touched = FMath::Max(Best->Touched, Offset + Size);

			Buffer->Handle = Best->Handle;
			Buffer->BaseOffset = Offset;
			Buffer->Chunk = Best;
			return true;
		}

		// The range stays in use until the GPU finishes the work recorded so far
		void Release(FWebPoolChunk* Chunk, uint64 Offset, uint64 Size)
		{
			if (bShutdown)
			{
				return;
			}
			FWebRHIQueue& Queue = GetQueue();
			Queue.OnCompleted(Queue.GetPendingSerial(), [this, Chunk, Offset, Size = Align(Size, Alignment)]()
			{
				if (!bShutdown)
				{
					Return(Chunk, Offset, Size);
				}
			});
		}

		FWebBufferPoolStats GetStats() const
		{
			FWebBufferPoolStats Stats;
			for (const FWebPoolChunk* Chunk : Chunks)
			{
				++Stats.Chunks;
				Stats.Buffers += Chunk->NumBuffers;
				Stats.ChunkBytes += Chunk->Size;
				Stats.UsedBytes += Chunk->Used;
				uint64 ChunkFree = 0;
				uint64 ChunkLargest = 0;
				for (const FWebPoolChunk::FRange& Range : Chunk->Free)
				{
					ChunkFree += Range.Size;
					ChunkLargest = FMath::Max(ChunkLargest, Range.Size);
				}
				Stats.FreeBytes += ChunkFree;
				Stats.FragmentedBytes += ChunkFree - ChunkLargest;
			}
			Stats.Dedicated = Dedicated;
			Stats.OverBudget = OverBudget;
			return Stats;
		}

		void Shutdown()
		{
			bShutdown = true;
			for (FWebPoolChunk* Chunk : Chunks)
			{
				wgpuBufferRelease(Chunk->Handle);
				delete Chunk;
			}

			Chunks.Empty();
		}

	private:
		// Best fit
		static int32 FindRange(const FWebPoolChunk& Chunk, uint64 Size)
		{
			int32 Found = INDEX_NONE;
			for (int32 Index = 0; Index < Chunk.Free.Num(); ++Index)
			{
				if (Chunk.Free[Index].Size >= Size && (Found == INDEX_NONE || Chunk.Free[Index].Size < Chunk.Free[Found].Size))
				{
					Found = Index;
				}
			}
			return Found;
		}

		FWebPoolChunk* CreateChunk(EWebPoolClass Class)
		{
			const FWebRHIDevice& Device = GetDevice();
			checkf(Device.Limits.minStorageBufferOffsetAlignment <= Alignment, TEXT("WebRHI: pooled buffers are %llu-byte aligned; the device binds storage buffers at %u-byte offsets"), Alignment, Device.Limits.minStorageBufferOffsetAlignment);

			WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
			Desc.label = { Class == EWebPoolClass::LongLived ? "WebRHIPoolLongLived" : "WebRHIPoolShortLived", WGPU_STRLEN };
			Desc.size = ChunkSize;
			Desc.usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst | WGPUBufferUsage_Vertex | WGPUBufferUsage_Storage;
			FWebPoolChunk* Chunk = new FWebPoolChunk();
			Chunk->Handle = wgpuDeviceCreateBuffer(Device.Device, &Desc);
			if (!Chunk->Handle)
			{
				UE_LOGF(LogWebRHI, Fatal, "Out of GPU memory creating a %llu-byte buffer pool chunk", ChunkSize);
			}
			Chunk->Size = ChunkSize;
			Chunk->Class = Class;
			Chunk->Free.Add({ 0, ChunkSize });
			Chunks.Add(Chunk);
			return Chunk;
		}

		void Return(FWebPoolChunk* Chunk, uint64 Offset, uint64 Size)
		{
			TArray<FWebPoolChunk::FRange>& Free = Chunk->Free;
			int32 Index = Algo::LowerBoundBy(Free, Offset, [](const FWebPoolChunk::FRange& Range) { return Range.Offset; });
			Free.Insert({ Offset, Size }, Index);
			if (Index + 1 < Free.Num() && Free[Index].Offset + Free[Index].Size == Free[Index + 1].Offset)
			{
				Free[Index].Size += Free[Index + 1].Size;
				Free.RemoveAt(Index + 1);
			}
			if (Index > 0 && Free[Index - 1].Offset + Free[Index - 1].Size == Free[Index].Offset)
			{
				Free[Index - 1].Size += Free[Index].Size;
				Free.RemoveAt(Index);
			}
			Chunk->Used -= Size;
			--Chunk->NumBuffers;

			// An empty chunk goes unless it is its class's only empty one, kept as a spare
			const bool bOtherEmpty = Chunk->Used == 0 && Chunks.ContainsByPredicate([Chunk](const FWebPoolChunk* Other) { return Other != Chunk && Other->Class == Chunk->Class && Other->Used == 0; });
			if (bOtherEmpty)
			{
				wgpuBufferRelease(Chunk->Handle);
				Chunks.Remove(Chunk);
				delete Chunk;
			}
		}

		TArray<FWebPoolChunk*> Chunks;
		TArray<uint8> Zeros;
		uint32 Dedicated = 0;
		uint32 OverBudget = 0;
		bool bShutdown = false;
	};

	static FBufferPool& GetBufferPool()
	{
		static FBufferPool Pool;
		return Pool;
	}
}

uint64 FWebGpuBuffer::GetHandleSize() const
{
	return Chunk ? Chunk->Size : Size;
}

FWebGpuBuffer::~FWebGpuBuffer()
{
	if (Chunk)
	{
		UE::WebRHI::GetBufferPool().Release(Chunk, BaseOffset, Size);
	}
	else if (Handle)
	{
		wgpuBufferRelease(Handle);
	}
}

FWebGpuTexture::~FWebGpuTexture()
{
	for (const TPair<uint64, WGPUTextureView>& View : Views)
	{
		wgpuTextureViewRelease(View.Value);
	}
	if (Handle)
	{
		wgpuTextureRelease(Handle);
	}
	if (Staging)
	{
		wgpuBufferRelease(Staging);
	}
}

WGPUTextureView FWebGpuTexture::GetView(const FWebTextureViewDesc& Desc)
{
	if (Viewport)
	{
		return Viewport->AcquireBackBufferView();
	}
	const uint64 Key = Desc.GetKey();
	if (WGPUTextureView* Found = Views.Find(Key))
	{
		return *Found;
	}
	WGPUTextureViewDescriptor ViewDesc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
	ViewDesc.format = Desc.Format;
	ViewDesc.dimension = Desc.Dimension;
	ViewDesc.aspect = Desc.Aspect;
	ViewDesc.baseMipLevel = Desc.BaseMip;
	ViewDesc.mipLevelCount = Desc.NumMips;
	ViewDesc.baseArrayLayer = Desc.BaseLayer;
	ViewDesc.arrayLayerCount = Desc.NumLayers;
	const bool bIsSrgbView = SrgbFormat != WGPUTextureFormat_Undefined && Desc.Format == SrgbFormat;
	if (bIsSrgbView)
	{
		ViewDesc.usage = wgpuTextureGetUsage(Handle) & ~WGPUTextureUsage_StorageBinding;
	}

	WGPUTextureView View = wgpuTextureCreateView(Handle, &ViewDesc);
	Views.Add(Key, View);
	return View;
}

WGPUTextureView FWebGpuTexture::GetRenderTargetView(uint32 MipIndex, uint32 Layer, bool bUseSrgb)
{
	FWebTextureViewDesc Desc;
	Desc.Dimension = WGPUTextureViewDimension_2D;
	Desc.Format = bUseSrgb && SrgbFormat != WGPUTextureFormat_Undefined ? SrgbFormat : Format;
	Desc.BaseMip = uint8(MipIndex);
	Desc.NumMips = 1;
	Desc.BaseLayer = Dimension == WGPUTextureDimension_3D ? 0 : uint16(Layer);
	Desc.NumLayers = 1;
	if (Dimension == WGPUTextureDimension_3D)
	{
		Desc.Dimension = WGPUTextureViewDimension_3D;
	}
	return GetView(Desc);
}

FWebGpuSampler::~FWebGpuSampler()
{
	if (Handle)
	{
		wgpuSamplerRelease(Handle);
	}
	if (NonFiltering)
	{
		wgpuSamplerRelease(NonFiltering);
	}
}

namespace UE::WebRHI
{
	static void CreateDedicatedBuffer(FWebGpuBuffer* Buffer, const TCHAR* Label, TConstArrayView<uint8> Data)
	{
		const FLabel Utf8(Label);
		WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		Desc.label = Utf8.View();
		Desc.size = Buffer->Size;
		Desc.usage = Buffer->Usage;
		Desc.mappedAtCreation = Data.Num() > 0;
		Buffer->Handle = wgpuDeviceCreateBuffer(GetDevice().Device, &Desc);
		if (!Buffer->Handle)
		{
			UE_LOGF(LogWebRHI, Fatal, "Out of GPU memory creating buffer '%ls' (%llu bytes)", Label, Buffer->Size);
		}
		if (Data.Num() > 0)
		{
			wgpuBufferWriteMappedRange(Buffer->Handle, 0, Data.GetData(), FMath::Min<uint64>(Data.Num(), Buffer->Size));
			wgpuBufferUnmap(Buffer->Handle);
		}
	}

	FWebGpuBuffer* CreateGpuBuffer(uint64 Size, WGPUBufferUsage Usage, const TCHAR* Name, const void* InitialData, uint64 InitialDataSize)
	{
		FWebGpuBuffer* Buffer = new FWebGpuBuffer();
		Buffer->Size = Align(FMath::Max<uint64>(Size, 4), 4);
		Buffer->Usage = Usage;

		TArray<uint8> Data;
		if (InitialData && InitialDataSize > 0)
		{
			Data.SetNumUninitialized(int64(Align(InitialDataSize, 4)));
			FMemory::Memcpy(Data.GetData(), InitialData, InitialDataSize);
			FMemory::Memzero(Data.GetData() + InitialDataSize, Data.Num() - InitialDataSize);
		}

		GetExecutor().Enqueue([Buffer, Label = FString(Name ? Name : TEXT("")), Data = MoveTemp(Data)]()
		{
			CreateDedicatedBuffer(Buffer, *Label, Data);
		});
		return Buffer;
	}

	FWebGpuBuffer* CreateReadOnlyGpuBuffer(uint64 Size, WGPUBufferUsage Usage, const TCHAR* Name, EWebPoolClass PoolClass, bool bZeroed)
	{
		FWebGpuBuffer* Buffer = new FWebGpuBuffer();
		Buffer->Size = Align(FMath::Max<uint64>(Size, 4), 4);
		Buffer->Usage = Usage;
		Buffer->PoolClass = PoolClass;
		GetExecutor().Enqueue([Buffer, Label = FString(Name ? Name : TEXT("")), bZeroed]()
		{
			if (Buffer->PoolClass == EWebPoolClass::None || !GetBufferPool().Allocate(Buffer, Buffer->PoolClass, bZeroed))
			{
				CreateDedicatedBuffer(Buffer, *Label, {});
			}
		});
		return Buffer;
	}

	void RenameGpuBuffer(FWebGpuBuffer* Buffer)
	{
		if (Buffer->Chunk)
		{
			FWebPoolChunk* OldChunk = Buffer->Chunk;
			const uint64 OldOffset = Buffer->BaseOffset;
			Buffer->Chunk = nullptr;
			Buffer->BaseOffset = 0;
			if (!GetBufferPool().Allocate(Buffer, Buffer->PoolClass, false))
			{
				CreateDedicatedBuffer(Buffer, TEXT("WebRHIRenamedBuffer"), {});
			}
			GetBufferPool().Release(OldChunk, OldOffset, Buffer->Size);
			return;
		}
		wgpuBufferRelease(Buffer->Handle);
		CreateDedicatedBuffer(Buffer, TEXT("WebRHIRenamedBuffer"), {});
	}

	FWebBufferPoolStats GetBufferPoolStats()
	{
		return GetBufferPool().GetStats();
	}

	void ShutdownBufferPool()
	{
		GetBufferPool().Shutdown();
	}

	static std::atomic<uint64> GUploadBytes[uint32(EWebUploadSource::Num)];
	static std::atomic<uint64> GUploadCalls[uint32(EWebUploadSource::Num)];

	void CountUpload(EWebUploadSource Source, uint64 Bytes)
	{
		GUploadBytes[uint32(Source)].fetch_add(Bytes, std::memory_order_relaxed);
		GUploadCalls[uint32(Source)].fetch_add(1, std::memory_order_relaxed);
	}

	void ConsumeUploadStats(uint64 (&OutBytes)[uint32(EWebUploadSource::Num)], uint64 (&OutCalls)[uint32(EWebUploadSource::Num)])
	{
		for (uint32 Index = 0; Index < uint32(EWebUploadSource::Num); ++Index)
		{
			OutBytes[Index] = GUploadBytes[Index].exchange(0, std::memory_order_relaxed);
			OutCalls[Index] = GUploadCalls[Index].exchange(0, std::memory_order_relaxed);
		}
	}

	const TCHAR* GetUploadSourceName(EWebUploadSource Source)
	{
		static const TCHAR* Names[] = { TEXT("locked vertex buffers"), TEXT("locked index buffers"), TEXT("locked storage buffers"), TEXT("other locked buffers"),
			TEXT("uniform buffer creates"), TEXT("uniform buffer updates"), TEXT("transient uniforms"), TEXT("buffer initial data"), TEXT("texture initial data"),
			TEXT("texture updates"), TEXT("pool zero fill") };
		static_assert(UE_ARRAY_COUNT(Names) == uint32(EWebUploadSource::Num));
		return Names[uint32(Source)];
	}

	void WriteGpuBuffer(FWebGpuBuffer* Buffer, uint64 Offset, const void* Data, uint64 Size, EWebUploadSource Source)
	{
		CountUpload(Source, Size);
		check(IsAligned(Offset, 4));
		TArray<uint8> Copy;
		Copy.SetNumUninitialized(int64(Align(Size, 4)));
		FMemory::Memcpy(Copy.GetData(), Data, Size);
		FMemory::Memzero(Copy.GetData() + Size, Copy.Num() - Size);
		GetExecutor().Enqueue([Buffer, Offset, Copy = MoveTemp(Copy)]()
		{
			const uint64 Length = FMath::Min<uint64>(Copy.Num(), Buffer->Size - Offset);
			wgpuQueueWriteBuffer(GetDevice().Queue, Buffer->Handle, Buffer->BaseOffset + Offset, Copy.GetData(), Length);
		});
	}

	// Uniform regions in size classes from 256 bytes to the page size, recycled once the GPU is past their last use
	class FUniformAllocator
	{
	public:
		static constexpr uint32 PageSize = 1u << 20;
		static constexpr uint32 MinClass = 8;
		static constexpr uint32 NumClasses = 13;

		FWebUniformRegion Allocate(uint32 Size)
		{
			const uint32 Alignment = GetAlignment();
			const uint32 Rounded = FMath::RoundUpToPowerOfTwo(Align(FMath::Max(Size, 16u), Alignment));
			const uint32 Class = FMath::CeilLogTwo(Rounded) - MinClass;

			FScopeLock Lock(&Mutex);
			if (Rounded > PageSize)
			{
				FWebUniformRegion Region;
				Region.Page = CreateGpuBuffer(Rounded, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, TEXT("WebRHIUniformLarge"));
				Region.Offset = 0;
				Region.Size = Size;
				return Region;
			}
			TArray<FWebUniformRegion>& Free = FreeLists[Class];
			if (Free.Num() > 0)
			{
				FWebUniformRegion Region = Free.Pop(EAllowShrinking::No);
				Region.Size = Size;
				return Region;
			}
			if (!CurrentPage || PageOffset + Rounded > PageSize)
			{
				CurrentPage = CreateGpuBuffer(PageSize, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, TEXT("WebRHIUniformPage"));
				Pages.Add(CurrentPage);
				PageOffset = 0;
			}
			FWebUniformRegion Region;
			Region.Page = CurrentPage;
			Region.Offset = PageOffset;
			Region.Size = Size;
			PageOffset += Rounded;
			return Region;
		}

		void Retire(const FWebUniformRegion& Region)
		{
			if (!Region.Page)
			{
				return;
			}

			const uint32 Rounded = FMath::RoundUpToPowerOfTwo(Align(FMath::Max(Region.Size, 16u), GetAlignment()));
			FWebRHIQueue& Queue = GetQueue();
			Queue.OnCompleted(Queue.GetPendingSerial(), [this, Region, Rounded]()
			{
				if (Rounded > PageSize)
				{
					delete Region.Page;
					return;
				}
				FScopeLock Lock(&Mutex);
				FreeLists[FMath::CeilLogTwo(Rounded) - MinClass].Add(Region);
			});
		}

		void Shutdown()
		{
			for (TArray<FWebUniformRegion>& Free : FreeLists)
			{
				Free.Empty();
			}

			for (FWebGpuBuffer* Page : Pages)
			{
				delete Page;
			}

			Pages.Empty();
			CurrentPage = nullptr;
			PageOffset = 0;
		}

		static uint32 GetAlignment()
		{
			return FMath::Max<uint32>(GetDevice().Limits.minUniformBufferOffsetAlignment, 256u);
		}

	private:
		FCriticalSection Mutex;
		TArray<FWebUniformRegion> FreeLists[NumClasses];
		TArray<FWebGpuBuffer*> Pages;
		FWebGpuBuffer* CurrentPage = nullptr;
		uint32 PageOffset = 0;
	};

	static FUniformAllocator& GetUniformAllocator()
	{
		static FUniformAllocator Allocator;
		return Allocator;
	}

	FWebUniformRegion AllocateUniform(uint32 Size)
	{
		return GetUniformAllocator().Allocate(Size);
	}

	void WriteUniform(const FWebUniformRegion& Region, const void* Data, EWebUploadSource Source)
	{
		WriteGpuBuffer(Region.Page, Region.Offset, Data, Region.Size, Source);
	}

	void RetireUniform(const FWebUniformRegion& Region)
	{
		GetUniformAllocator().Retire(Region);
	}

	void ShutdownUniformAllocator()
	{
		GetUniformAllocator().Shutdown();
	}

	uint32 GetUniformAlignment()
	{
		return FUniformAllocator::GetAlignment();
	}

	static WGPUBufferUsage GetBufferUsage(EBufferUsageFlags Usage)
	{
		WGPUBufferUsage Result = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst | WGPUBufferUsage_Vertex | WGPUBufferUsage_Index | WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect;
		if (EnumHasAnyFlags(Usage, EBufferUsageFlags::UniformBuffer))
		{
			Result |= WGPUBufferUsage_Uniform;
		}
		return Result;
	}

	static WGPUTextureViewDimension ToViewDimension(FRHIViewDesc::EDimension Dimension)
	{
		switch (Dimension)
		{
		case FRHIViewDesc::EDimension::Texture2DArray: return WGPUTextureViewDimension_2DArray;
		case FRHIViewDesc::EDimension::TextureCube: return WGPUTextureViewDimension_Cube;
		case FRHIViewDesc::EDimension::TextureCubeArray: return WGPUTextureViewDimension_CubeArray;
		case FRHIViewDesc::EDimension::Texture3D: return WGPUTextureViewDimension_3D;
		default: return WGPUTextureViewDimension_2D;
		}
	}

	static void LogOnce(const FString& Message)
	{
		static FCriticalSection Mutex;
		static TSet<FString> Logged;
		FScopeLock Lock(&Mutex);
		bool bAlreadyLogged = false;
		Logged.Add(Message, &bAlreadyLogged);
		if (!bAlreadyLogged)
		{
			UE_LOGF(LogWebRHI, Warning, "%ls", *Message);
		}
	}

	static FWebBindingSource MakeBufferSource(FRHIBuffer* Buffer, const FRHIViewDesc::FBuffer::FViewInfo& Info, bool bUAV)
	{
		FWebBindingSource Source;
		Source.Format = Info.Format;
		Source.bStructured = Info.BufferType != FRHIViewDesc::EBufferType::Typed;
		if (Info.BufferType == FRHIViewDesc::EBufferType::Typed)
		{
			const FWebFormatInfo& FormatInfo = GetFormatInfo(Info.Format);
			Source.FormatCode = FormatInfo.TypedBufferCode;
			if (Source.FormatCode == 0)
			{
				LogOnce(FString::Printf(TEXT("WebRHI: typed buffer view of '%s' uses %s, which has no typed-buffer encoding"), *Buffer->GetName().ToString(), GPixelFormats[Info.Format].Name));
			}
			else if (bUAV && !FormatInfo.bTypedBufferStore)
			{
				LogOnce(FString::Printf(TEXT("WebRHI: writable typed buffer view of '%s' uses %s; components narrower than 32 bits are written by non-atomic read-modify-write, so concurrent writes to neighbouring elements race. The format does not report BufferStore."),
					*Buffer->GetName().ToString(), GPixelFormats[Info.Format].Name));
			}

			if (Source.FormatCode != 0 && !IsAligned(Info.SizeInBytes, 4))
			{
				LogOnce(FString::Printf(TEXT("WebRHI: typed buffer view of '%s' is %u bytes, not a whole number of 32-bit words; shaders see its size rounded up"), *Buffer->GetName().ToString(), Info.SizeInBytes));
			}
		}

		if (!IsAligned(Info.OffsetInBytes, GetDevice().Limits.minStorageBufferOffsetAlignment))
		{
			LogOnce(FString::Printf(TEXT("WebRHI: view of '%s' starts at byte %u, which is not a multiple of the storage buffer offset alignment (%u)"),
				*Buffer->GetName().ToString(), Info.OffsetInBytes, GetDevice().Limits.minStorageBufferOffsetAlignment));
		}
		return Source;
	}

	static FWebGpuTextureView* MakeTextureView(FWebRHITexture* Texture, WGPUTextureViewDimension Dimension, uint32 BaseMip, uint32 NumMips, uint32 BaseSlice, uint32 NumSlices, ERHITexturePlane Plane, bool bSRGB, EPixelFormat ViewFormat)
	{
		FWebGpuTexture* Gpu = Texture->Gpu;
		FWebGpuTextureView* View = new FWebGpuTextureView();
		View->Texture = Gpu;
		FWebTextureViewDesc& Desc = View->Desc;
		Desc.Dimension = Dimension;
		Desc.BaseMip = uint8(BaseMip);
		Desc.NumMips = uint8(FMath::Max(NumMips, 1u));
		const uint32 FacesPerSlice = (Dimension == WGPUTextureViewDimension_Cube || Dimension == WGPUTextureViewDimension_CubeArray) ? 6 : 1;
		const bool bIsArrayView = Dimension == WGPUTextureViewDimension_2DArray || Dimension == WGPUTextureViewDimension_CubeArray;
		if (Dimension == WGPUTextureViewDimension_3D)
		{
			Desc.BaseLayer = 0;
			Desc.NumLayers = 1;
		}
		else
		{
			Desc.BaseLayer = uint16(BaseSlice * FacesPerSlice);
			Desc.NumLayers = uint16((bIsArrayView ? FMath::Max(NumSlices, 1u) : 1u) * FacesPerSlice);
		}

		const bool bStencil = Plane == ERHITexturePlane::Stencil || ViewFormat == PF_X24_G8;
		if (Gpu->bDepth)
		{
			Desc.Aspect = bStencil ? WGPUTextureAspect_StencilOnly : WGPUTextureAspect_DepthOnly;
			Desc.Format = WGPUTextureFormat_Undefined;
		}
		else
		{
			Desc.Aspect = WGPUTextureAspect_All;
			Desc.Format = bSRGB && Gpu->SrgbFormat != WGPUTextureFormat_Undefined ? Gpu->SrgbFormat : Gpu->Format;
		}
		View->SampleType = GetNaturalSampleType(Gpu->Format, bStencil && Gpu->bStencil);
		View->Texel = GetTexelFormat(Gpu->Format);
		return View;
	}

	uint64 CalcTextureSize(const FRHITextureDesc& Desc, uint32 FirstMipIndex)
	{
		uint64 Size = 0;
		for (uint32 MipIndex = FirstMipIndex; MipIndex < Desc.NumMips; ++MipIndex)
		{
			Size += UE::RHITextureUtils::CalculateTextureMipSize(Desc, MipIndex);
		}

		const uint32 FaceCount = Desc.IsTextureCube() ? 6 : 1;
		return Size * FaceCount * Desc.ArraySize * ToSampleCount(Desc.NumSamples);
	}
}

using namespace UE::WebRHI;

FWebRHIBuffer::FWebRHIBuffer(const FRHIBufferCreateDesc& CreateDesc)
	: FRHIBuffer(CreateDesc)
{
	const EBufferUsageFlags Usage = CreateDesc.Usage;
	const bool bShaderRead = EnumHasAnyFlags(Usage, EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::ByteAddressBuffer);
	const bool bOtherUse = EnumHasAnyFlags(Usage, EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::DrawIndirect | EBufferUsageFlags::IndexBuffer
		| EBufferUsageFlags::UniformBuffer | EBufferUsageFlags::AccelerationStructure | EBufferUsageFlags::NullResource | EBufferUsageFlags::ReservedResource);
	if (bShaderRead && !bOtherUse)
	{
		const EWebPoolClass PoolClass = EnumHasAnyFlags(Usage, EBufferUsageFlags::Static) ? EWebPoolClass::LongLived : EWebPoolClass::ShortLived;
		const bool bZeroed = CreateDesc.InitAction != ERHIBufferInitAction::ResourceArray && CreateDesc.InitAction != ERHIBufferInitAction::Initializer;
		Gpu = CreateReadOnlyGpuBuffer(CreateDesc.Size, GetBufferUsage(Usage), CreateDesc.DebugName, PoolClass, bZeroed);
	}
	else
	{
		Gpu = CreateGpuBuffer(CreateDesc.Size, GetBufferUsage(Usage), CreateDesc.DebugName);
	}
}

FWebRHIBuffer::~FWebRHIBuffer()
{
	DeleteOnExecutor(Gpu);
	if (LockData)
	{
		FMemory::Free(LockData);
	}
}

void FWebRHIBuffer::TakeOwnership(FWebRHIBuffer& Other)
{
	Swap(Gpu, Other.Gpu);
	FRHIBuffer::TakeOwnership(Other);
}

FWebGpuBuffer* FWebRHIBuffer::ReleaseOwnership()
{
	FRHIBuffer::ReleaseOwnership();
	FWebGpuBuffer* Released = Gpu;
	Gpu = nullptr;
	return Released;
}

FWebRHITexture::FWebRHITexture(const FRHITextureCreateDesc& CreateDesc, FWebGpuViewport* Viewport)
	: FRHITexture(CreateDesc)
{
	const FWebFormatInfo& Info = GetFormatInfo(CreateDesc.Format);
	checkf(Viewport || Info.Format != WGPUTextureFormat_Undefined, TEXT("WebRHI: texture '%s' uses %s, which has no WebGPU texture format"), *GetName().ToString(), GPixelFormats[CreateDesc.Format].Name);
	Gpu = new FWebGpuTexture();
	Gpu->PixelFormat = CreateDesc.Format;
	Gpu->Format = Viewport ? Viewport->GetFormat() : Info.Format;
	Gpu->SrgbFormat = Viewport ? WGPUTextureFormat_Undefined : Info.SrgbFormat;
	Gpu->Width = CreateDesc.Extent.X;
	Gpu->Height = CreateDesc.Extent.Y;
	Gpu->Depth = CreateDesc.Dimension == ETextureDimension::Texture3D ? CreateDesc.Depth : 1;
	Gpu->bCube = CreateDesc.IsTextureCube();
	Gpu->bArray = CreateDesc.IsTextureArray();
	Gpu->NumLayers = CreateDesc.Dimension == ETextureDimension::Texture3D ? 1 : CreateDesc.ArraySize * (Gpu->bCube ? 6 : 1);
	Gpu->NumMips = CreateDesc.NumMips;
	Gpu->NumSamples = ToSampleCount(CreateDesc.NumSamples);
	Gpu->Dimension = CreateDesc.Dimension == ETextureDimension::Texture3D ? WGPUTextureDimension_3D : WGPUTextureDimension_2D;
	Gpu->bDepth = Info.bDepth;
	Gpu->bStencil = Info.bStencil;
	Gpu->bSRGB = EnumHasAnyFlags(CreateDesc.Flags, ETextureCreateFlags::SRGB);
	Gpu->Viewport = Viewport;

	const bool bOnlyStreamableTexturesInTexturePool = false;
	const bool bAllocating = true;
	UE::RHICore::UpdateGlobalTextureStats(CreateDesc, CalcTextureSize(CreateDesc, 0), bOnlyStreamableTexturesInTexturePool, bAllocating);

	if (Viewport)
	{
		const bool bSRGBView = false;
		DefaultView = MakeTextureView(this, WGPUTextureViewDimension_2D, 0, 1, 0, 1, ERHITexturePlane::Primary, bSRGBView, CreateDesc.Format);
		return;
	}

	if (Info.Format == WGPUTextureFormat_Undefined)
	{
		UE_LOGF(LogWebRHI, Error, "Texture '%ls' uses %ls, which WebRHI cannot create", CreateDesc.DebugName ? CreateDesc.DebugName : TEXT(""), GPixelFormats[CreateDesc.Format].Name);
	}

	if (EnumHasAnyFlags(CreateDesc.Flags, ETextureCreateFlags::CPUReadback))
	{
		const FIntPoint Block = GetBlockSize(Gpu->Format);
		const uint32 BytesPerRow = Align(FMath::DivideAndRoundUp<uint32>(Gpu->Width, Block.X) * GetBytesPerBlock(Gpu->Format), 256u);
		const uint32 Rows = FMath::DivideAndRoundUp<uint32>(Gpu->Height, Block.Y);
		Gpu->StagingBytesPerRow = BytesPerRow;
		Gpu->StagingSize = uint64(BytesPerRow) * Rows * FMath::Max(Gpu->Depth, Gpu->NumLayers);
		GetExecutor().Enqueue([Gpu = Gpu]()
		{
			WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
			Desc.size = Gpu->StagingSize;
			Desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
			Gpu->Staging = wgpuDeviceCreateBuffer(GetDevice().Device, &Desc);
		});
		return;
	}

	WGPUTextureUsage Usage = WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst | WGPUTextureUsage_TextureBinding;
	const bool bRenderTarget = EnumHasAnyFlags(CreateDesc.Flags, ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::DepthStencilTargetable | ETextureCreateFlags::ResolveTargetable | ETextureCreateFlags::DepthStencilResolveTarget);
	const bool bUAV = EnumHasAnyFlags(CreateDesc.Flags, ETextureCreateFlags::UAV);
	if (Info.bRenderable && (bRenderTarget || bUAV))
	{
		Usage |= WGPUTextureUsage_RenderAttachment;
	}
	if (bUAV && CreateDesc.NumSamples <= 1)
	{
		if (Info.bStorage)
		{
			Usage |= WGPUTextureUsage_StorageBinding;
		}
		else
		{
			LogOnce(FString::Printf(TEXT("WebRHI: %s has no storage texture support on this device; UAVs of '%s' cannot be bound"), GPixelFormats[CreateDesc.Format].Name, CreateDesc.DebugName ? CreateDesc.DebugName : TEXT("")));
		}
	}

	GetExecutor().Enqueue([Gpu = Gpu, Usage, Label = FString(CreateDesc.DebugName ? CreateDesc.DebugName : TEXT(""))]()
	{
		const FLabel Utf8(*Label);
		WGPUTextureDescriptor Desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
		Desc.label = Utf8.View();
		Desc.usage = Usage;
		Desc.dimension = Gpu->Dimension;
		Desc.size = { Gpu->Width, Gpu->Height, Gpu->Dimension == WGPUTextureDimension_3D ? Gpu->Depth : Gpu->NumLayers };
		Desc.format = Gpu->Format;
		Desc.mipLevelCount = Gpu->NumMips;
		Desc.sampleCount = Gpu->NumSamples;
		if (Gpu->SrgbFormat != WGPUTextureFormat_Undefined)
		{
			Desc.viewFormatCount = 1;
			Desc.viewFormats = &Gpu->SrgbFormat;
		}
		Gpu->Handle = wgpuDeviceCreateTexture(GetDevice().Device, &Desc);
		if (!Gpu->Handle)
		{
			UE_LOGF(LogWebRHI, Fatal, "Out of GPU memory creating texture '%ls'", *Label);
		}
	});

	WGPUTextureViewDimension Dimension = WGPUTextureViewDimension_2D;
	switch (CreateDesc.Dimension)
	{
	case ETextureDimension::Texture2DArray: Dimension = WGPUTextureViewDimension_2DArray; break;
	case ETextureDimension::Texture3D: Dimension = WGPUTextureViewDimension_3D; break;
	case ETextureDimension::TextureCube: Dimension = WGPUTextureViewDimension_Cube; break;
	case ETextureDimension::TextureCubeArray: Dimension = WGPUTextureViewDimension_CubeArray; break;
	default: break;
	}
	DefaultView = MakeTextureView(this, Dimension, 0, Gpu->NumMips, 0, CreateDesc.ArraySize, ERHITexturePlane::Primary, Gpu->bSRGB, CreateDesc.Format);
}

FWebRHITexture::~FWebRHITexture()
{
	const bool bOnlyStreamableTexturesInTexturePool = false;
	const bool bAllocating = false;
	const FRHITextureDesc& Desc = GetDesc();
	UE::RHICore::UpdateGlobalTextureStats(Desc, CalcTextureSize(Desc, 0), bOnlyStreamableTexturesInTexturePool, bAllocating);

	DeleteOnExecutor(DefaultView);
	DeleteOnExecutor(Gpu);
	for (TPair<uint32, FLock>& Lock : Locks)
	{
		FMemory::Free(Lock.Value.Data);
	}
}

FWebRHIShaderResourceView::FWebRHIShaderResourceView(FRHIViewableResource* Resource, const FRHIViewDesc& ViewDesc)
	: FRHIShaderResourceView(Resource, ViewDesc)
{
	if (ViewDesc.IsBuffer())
	{
		const FRHIViewDesc::FBufferSRV::FViewInfo Info = ViewDesc.Buffer.SRV.GetViewInfo(GetBuffer());
		BufferSource = MakeBufferSource(GetBuffer(), Info, false);
		return;
	}
	FWebRHITexture* Texture = FWebRHITexture::Cast(GetTexture());
	const FRHIViewDesc::FTextureSRV::FViewInfo Info = ViewDesc.Texture.SRV.GetViewInfo(Texture);
	TextureView = MakeTextureView(Texture, ToViewDimension(Info.Dimension), Info.MipRange.First, Info.MipRange.Num, Info.ArrayRange.First, Info.ArrayRange.Num, Info.Plane, Info.bSRGB, Info.Format);
}

FWebRHIShaderResourceView::~FWebRHIShaderResourceView()
{
	DeleteOnExecutor(TextureView);
}

FWebBindingSource FWebRHIShaderResourceView::GetSource() const
{
	if (TextureView)
	{
		FWebBindingSource Source;
		Source.TextureView = TextureView;
		return Source;
	}
	FWebBindingSource Source = BufferSource;
	const FRHIViewDesc::FBufferSRV::FViewInfo Info = ViewDesc.Buffer.SRV.GetViewInfo(GetBuffer());
	Source.Offset = Info.OffsetInBytes;
	Source.Size = Info.SizeInBytes;
	Source.Buffer = static_cast<FWebRHIBuffer*>(GetBuffer())->Gpu;
	if (!Source.Buffer)
	{
		return Source;
	}

	if (Source.Size == 0 || Source.Offset + Source.Size > Source.Buffer->Size)
	{
		Source.Size = uint32(Source.Buffer->Size - FMath::Min<uint64>(Source.Offset, Source.Buffer->Size));
	}
	return Source;
}

FWebRHIUnorderedAccessView::FWebRHIUnorderedAccessView(FRHIViewableResource* Resource, const FRHIViewDesc& ViewDesc)
	: FRHIUnorderedAccessView(Resource, ViewDesc)
{
	if (ViewDesc.IsBuffer())
	{
		const FRHIViewDesc::FBufferUAV::FViewInfo Info = ViewDesc.Buffer.UAV.GetViewInfo(GetBuffer());
		BufferSource = MakeBufferSource(GetBuffer(), Info, true);
		return;
	}
	FWebRHITexture* Texture = FWebRHITexture::Cast(GetTexture());
	const FRHIViewDesc::FTextureUAV::FViewInfo Info = ViewDesc.Texture.UAV.GetViewInfo(Texture);
	WGPUTextureViewDimension Dimension = ToViewDimension(Info.Dimension);
	if (Dimension == WGPUTextureViewDimension_Cube || Dimension == WGPUTextureViewDimension_CubeArray)
	{
		Dimension = WGPUTextureViewDimension_2DArray;
	}
	const uint32 FacesPerSlice = ToViewDimension(Info.Dimension) == WGPUTextureViewDimension_Cube || ToViewDimension(Info.Dimension) == WGPUTextureViewDimension_CubeArray ? 6 : 1;
	TextureView = MakeTextureView(Texture, Dimension, Info.MipLevel, 1, Info.ArrayRange.First * FacesPerSlice, Info.ArrayRange.Num * FacesPerSlice, Info.Plane, false, Info.Format);
	MipLevel = Info.MipLevel;
	if (Info.Format != Texture->GetFormat() && GetFormatInfo(Info.Format).Format != Texture->Gpu->Format)
	{
		LogOnce(FString::Printf(TEXT("WebRHI: UAV of '%s' reinterprets %s as %s; WebGPU views keep the texture's format"),
			*Texture->GetName().ToString(), GPixelFormats[Texture->GetFormat()].Name, GPixelFormats[Info.Format].Name));
	}
}

FWebRHIUnorderedAccessView::~FWebRHIUnorderedAccessView()
{
	DeleteOnExecutor(TextureView);
}

FWebBindingSource FWebRHIUnorderedAccessView::GetSource() const
{
	if (TextureView)
	{
		FWebBindingSource Source;
		Source.TextureView = TextureView;
		return Source;
	}
	FWebBindingSource Source = BufferSource;
	const FRHIViewDesc::FBufferUAV::FViewInfo Info = ViewDesc.Buffer.UAV.GetViewInfo(GetBuffer());
	Source.Offset = Info.OffsetInBytes;
	Source.Size = Info.SizeInBytes;
	Source.Buffer = static_cast<FWebRHIBuffer*>(GetBuffer())->Gpu;
	if (!Source.Buffer)
	{
		return Source;
	}

	if (Source.Size == 0 || Source.Offset + Source.Size > Source.Buffer->Size)
	{
		Source.Size = uint32(Source.Buffer->Size - FMath::Min<uint64>(Source.Offset, Source.Buffer->Size));
	}
	return Source;
}

static WGPUAddressMode ToAddressMode(ESamplerAddressMode Mode)
{
	switch (Mode)
	{
	case AM_Wrap: return WGPUAddressMode_Repeat;
	case AM_Mirror: return WGPUAddressMode_MirrorRepeat;
	case AM_Clamp: return WGPUAddressMode_ClampToEdge;
	case AM_Border: return WGPUAddressMode_ClampToEdge;
	default: return WGPUAddressMode_ClampToEdge;
	}
}

FWebRHISamplerState::FWebRHISamplerState(const FSamplerStateInitializerRHI& Initializer)
{
	Gpu = new FWebGpuSampler();
	WGPUSamplerDescriptor Desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
	Desc.addressModeU = ToAddressMode(Initializer.AddressU);
	Desc.addressModeV = ToAddressMode(Initializer.AddressV);
	Desc.addressModeW = ToAddressMode(Initializer.AddressW);
	switch (Initializer.Filter)
	{
	case SF_Point:
		Desc.magFilter = Desc.minFilter = WGPUFilterMode_Nearest;
		Desc.mipmapFilter = WGPUMipmapFilterMode_Nearest;
		break;
	case SF_Bilinear:
		Desc.magFilter = Desc.minFilter = WGPUFilterMode_Linear;
		Desc.mipmapFilter = WGPUMipmapFilterMode_Nearest;
		break;
	default:
		Desc.magFilter = Desc.minFilter = WGPUFilterMode_Linear;
		Desc.mipmapFilter = WGPUMipmapFilterMode_Linear;
		break;
	}

	const uint32 MaxAnisotropy = ComputeAnisotropyRT(Initializer.MaxAnisotropy);
	if ((Initializer.Filter == SF_AnisotropicLinear || Initializer.Filter == SF_AnisotropicPoint) && MaxAnisotropy > 1)
	{
		Desc.magFilter = Desc.minFilter = WGPUFilterMode_Linear;
		Desc.mipmapFilter = WGPUMipmapFilterMode_Linear;
		Desc.maxAnisotropy = uint16(FMath::Min<uint32>(MaxAnisotropy, 16));
	}
	Desc.lodMinClamp = FMath::Max(Initializer.MinMipLevel, 0.0f);
	Desc.lodMaxClamp = FMath::Max(Initializer.MaxMipLevel, Desc.lodMinClamp);
	if (Initializer.MipBias != 0.0f)
	{
		LogOnce(FString::Printf(TEXT("WebRHI: WebGPU samplers have no LOD bias; a mip bias of %.2f is ignored"), Initializer.MipBias));
	}

	switch (Initializer.SamplerComparisonFunction.GetValue())
	{
	case SCF_Never:
		break;
	case SCF_Less:
		Desc.compare = WGPUCompareFunction_Less;
		Gpu->bComparison = true;
		break;
	}

	Gpu->bFiltering = Desc.magFilter == WGPUFilterMode_Linear || Desc.minFilter == WGPUFilterMode_Linear || Desc.mipmapFilter == WGPUMipmapFilterMode_Linear;

	GetExecutor().Enqueue([Gpu = Gpu, Desc]()
	{
		Gpu->Handle = wgpuDeviceCreateSampler(GetDevice().Device, &Desc);
		WGPUSamplerDescriptor Nearest = Desc;
		Nearest.magFilter = Nearest.minFilter = WGPUFilterMode_Nearest;
		Nearest.mipmapFilter = WGPUMipmapFilterMode_Nearest;
		Nearest.maxAnisotropy = 1;
		Gpu->NonFiltering = wgpuDeviceCreateSampler(GetDevice().Device, &Nearest);
	});
}

FWebRHISamplerState::~FWebRHISamplerState()
{
	DeleteOnExecutor(Gpu);
}

FWebRHIUniformBuffer::FWebRHIUniformBuffer(const FRHIUniformBufferLayout* InLayout, const void* Contents)
	: FRHIUniformBuffer(InLayout)
{
	const FRHIUniformBufferLayout& UBLayout = GetLayout();
	if (UBLayout.ConstantBufferSize > 0)
	{
		Region = AllocateUniform(UBLayout.ConstantBufferSize);
		if (Contents)
		{
			WriteUniform(Region, Contents, EWebUploadSource::UniformBufferCreate);
		}
	}
	if (const int32 NumResources = UBLayout.Resources.Num())
	{
		ResourceTable.SetNumZeroed(NumResources);
		if (Contents)
		{
			SetResources(Contents);
		}
	}
}

FWebRHIUniformBuffer::~FWebRHIUniformBuffer()
{
	if (Region.Page)
	{
		GetExecutor().Enqueue([Region = Region]() { RetireUniform(Region); });
	}
}

void FWebRHIUniformBuffer::SetResources(const void* Contents)
{
	const FRHIUniformBufferLayout& UBLayout = GetLayout();
	for (int32 Index = 0; Index < UBLayout.Resources.Num(); ++Index)
	{
		ResourceTable[Index] = GetShaderParameterResourceRHI(Contents, UBLayout.Resources[Index].MemberOffset, UBLayout.Resources[Index].MemberType);
	}
}

void FWebRHIUniformBuffer::SetResources(TConstArrayView<FRHIResource*> Resources)
{
	for (int32 Index = 0; Index < Resources.Num(); ++Index)
	{
		ResourceTable[Index] = Resources[Index];
	}
}

FWebRHIStagingBuffer::~FWebRHIStagingBuffer()
{
	DeleteOnExecutor(Gpu);
}

void* FWebRHIStagingBuffer::Lock(uint32 Offset, uint32 NumBytes)
{
	if (void* Shadowed = LockShadow(Offset, NumBytes))
	{
		return Shadowed;
	}
	return Mapped.Num() >= int64(Offset) + NumBytes ? Mapped.GetData() + Offset : nullptr;
}

void* FWebRHIStagingBuffer::LockShadow(uint32 Offset, uint32 NumBytes)
{
	FWebStagingShadow* Shadow = Gpu ? Gpu->Shadow.Get() : nullptr;
	const uint64 Recorded = Shadow ? Shadow->Recorded.load() : 0;
	if (Recorded == 0 || Shadow->Valid.load() != Recorded || Shadow->Data.Num() < int64(Offset) + NumBytes)
	{
		return nullptr;
	}
	return Shadow->Data.GetData() + Offset;
}

void FWebRHIStagingBuffer::Unlock()
{
}
