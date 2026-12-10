// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RequiredProgramMainCPPInclude.h"
#include "DynamicRHI.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "Serialization/MemoryWriter.h"
#include "WebRHIStandalone.h"
#include "WebShaderCode.h"

#if PLATFORM_WINDOWS
#elif PLATFORM_WASM
#include "Wasm/WebRHIBrowserDevice.h"
#include <emscripten/emscripten.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWebRHITests, Log, All);

IMPLEMENT_APPLICATION(WebRHITests, "WebRHITests");

// RHI-level checks that need no cooked shaders, so they run in the browser without a cooked engine: uploads, copies, UAV
// clears, staging readback and fences (a subset of the RHITests plugin's buffer, texture and readback tests), and gather
// heaps through a hand-written container.
namespace WebRHITests
{
	static FRHICommandListImmediate& CmdList()
	{
		return FRHICommandListImmediate::Get();
	}

	namespace
	{
		class FWebGpuErrorCounter final : public FOutputDevice
		{
		public:
			FWebGpuErrorCounter()
				: NumUncapturedErrorsAtStart(UE::WebRHI::GetNumUncapturedErrors())
			{
				GLog->AddOutputDevice(this);
			}

			virtual ~FWebGpuErrorCounter() override
			{
				GLog->RemoveOutputDevice(this);
			}

			int32 GetNumWhenIdle()
			{
				CmdList().SubmitAndBlockUntilGPUIdle();
				GLog->Flush();
				const int32 NumUncapturedErrors = UE::WebRHI::GetNumUncapturedErrors() - NumUncapturedErrorsAtStart;
				return NumUncapturedErrors + NumPipelineErrors;
			}

			virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
			{
				const bool bIsError = (Verbosity & ELogVerbosity::VerbosityMask) <= ELogVerbosity::Error;
				const bool bIsPipelineError = FCString::Strfind(Message, TEXT("Pipeline creation failed")) != nullptr;
				NumPipelineErrors += bIsError && bIsPipelineError ? 1 : 0;
			}

		private:
			int32 NumUncapturedErrorsAtStart = 0;
			int32 NumPipelineErrors = 0;
		};
	}

	static FBufferRHIRef CreateBuffer(const TCHAR* Name, uint32 Size, uint32 Stride, EBufferUsageFlags Usage)
	{
		const FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::Create(Name, Size, Stride, Usage | EBufferUsageFlags::SourceCopy)
			.SetInitialState(ERHIAccess::UAVMask);
		return CmdList().CreateBuffer(Desc);
	}

	static void Write(FRHIBuffer* Buffer, TConstArrayView<uint8> Bytes)
	{
		void* Data = CmdList().LockBuffer(Buffer, 0, Bytes.Num(), RLM_WriteOnly);
		FMemory::Memcpy(Data, Bytes.GetData(), Bytes.Num());
		CmdList().UnlockBuffer(Buffer);
	}

	static TArray<uint8> Read(FRHIBuffer* Buffer, uint32 Offset, uint32 Size)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Size);
		const void* Data = CmdList().LockBuffer(Buffer, Offset, Size, RLM_ReadOnly);
		FMemory::Memcpy(Bytes.GetData(), Data, Size);
		CmdList().UnlockBuffer(Buffer);
		return Bytes;
	}

	static TArray<uint8> Pattern(uint32 Size, uint32 Seed)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Size);
		for (uint32 Index = 0; Index < Size; ++Index)
		{
			Bytes[Index] = uint8(((Index + 1) * 2654435761u + Seed * 40503u) >> 24);
		}
		return Bytes;
	}

	static bool BufferUploadAndReadBack()
	{
		const TArray<uint8> Bytes = Pattern(4096, 1);
		FBufferRHIRef Buffer = CreateBuffer(TEXT("Upload"), Bytes.Num(), 4, EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer);
		Write(Buffer, Bytes);
		const TArray<uint8> Partial = Read(Buffer, 6, 21);
		return FMemory::Memcmp(Partial.GetData(), Bytes.GetData() + 6, 21) == 0;
	}

	static bool CopyBufferRegion()
	{
		const TArray<uint8> Bytes = Pattern(1024, 2);
		FBufferRHIRef Source = CreateBuffer(TEXT("CopySource"), 1024, 4, EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer);
		FBufferRHIRef Dest = CreateBuffer(TEXT("CopyDest"), 1024, 4, EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer);
		Write(Source, Bytes);
		Write(Dest, TArray<uint8>(Pattern(1024, 0)));
		CmdList().CopyBufferRegion(Dest, 256, Source, 64, 512);
		const TArray<uint8> Result = Read(Dest, 0, 1024);
		const TArray<uint8> Untouched = Pattern(1024, 0);
		return FMemory::Memcmp(Result.GetData() + 256, Bytes.GetData() + 64, 512) == 0
			&& FMemory::Memcmp(Result.GetData(), Untouched.GetData(), 256) == 0
			&& FMemory::Memcmp(Result.GetData() + 768, Untouched.GetData() + 768, 256) == 0;
	}

	// Byte-granular copies run as a compute copy; pooled read-only buffers share one GPU buffer, which also covers a copy within one buffer
	static bool CopyBufferRegionUnaligned()
	{
		struct FCase
		{
			uint32 SourceOffset;
			uint32 DestOffset;
			uint32 NumBytes;
		};
		const FCase Cases[] =
		{
			{ 49, 80, 7 },
			{ 48, 81, 13 },
			{ 51, 82, 1027 },
			{ 50, 83, 1 },
			{ 1, 2, 2 },
			{ 3, 0, 4093 },
			{ 0, 1, 4095 },
			{ 300, 7, 999 },
			{ 7, 300, 999 },
		};
		const uint32 Size = 4096;
		const TArray<uint8> Bytes = Pattern(Size, 6);
		const TArray<uint8> Untouched = Pattern(Size, 7);
		bool bOk = true;
		for (const EBufferUsageFlags Usage : { EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer, EBufferUsageFlags::Static | EBufferUsageFlags::ByteAddressBuffer | EBufferUsageFlags::ShaderResource })
		{
			for (const FCase& Case : Cases)
			{
				FBufferRHIRef Source = CreateBuffer(TEXT("UnalignedCopySource"), Size, 4, Usage);
				FBufferRHIRef Dest = CreateBuffer(TEXT("UnalignedCopyDest"), Size, 4, Usage);
				Write(Source, Bytes);
				Write(Dest, Untouched);
				CmdList().CopyBufferRegion(Dest, Case.DestOffset, Source, Case.SourceOffset, Case.NumBytes);
				const TArray<uint8> Result = Read(Dest, 0, Size);
				const uint32 End = Case.DestOffset + Case.NumBytes;
				const bool bCopied = FMemory::Memcmp(Result.GetData() + Case.DestOffset, Bytes.GetData() + Case.SourceOffset, Case.NumBytes) == 0;
				const bool bHeadKept = FMemory::Memcmp(Result.GetData(), Untouched.GetData(), Case.DestOffset) == 0;
				const bool bTailKept = FMemory::Memcmp(Result.GetData() + End, Untouched.GetData() + End, Size - End) == 0;
				if (!bCopied || !bHeadKept || !bTailKept)
				{
					UE_LOGF(LogWebRHITests, Display, "CopyBufferRegionUnaligned: %u bytes from %u to %u: copied %d, head kept %d, tail kept %d", Case.NumBytes, Case.SourceOffset, Case.DestOffset, bCopied, bHeadKept, bTailKept);
					bOk = false;
				}
			}
		}

		return bOk;
	}

	// An offset view of 16-bit elements (at the storage offset alignment the RHI reports) clears through the unaligned path,
	// saturating the value and keeping the rest of its last word
	static bool ClearTypedBufferOffsetView()
	{
		const uint32 Size = 512;
		const uint32 Offset = uint32(RHIGetMinimumAlignmentForBufferBackedSRV(PF_R16_UINT));
		FBufferRHIRef Buffer = CreateBuffer(TEXT("ClearTyped"), Size, 0, EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer | EBufferUsageFlags::UnorderedAccess);
		Write(Buffer, Pattern(Size, 3));
		FUnorderedAccessViewRHIRef View = CmdList().CreateUnorderedAccessView(Buffer, FRHIViewDesc::CreateBufferUAV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(PF_R16_UINT)
			.SetOffsetInBytes(Offset)
			.SetNumElements(13));
		CmdList().ClearUAVUint(View, FUintVector4(0x12345678u, 0, 0, 0));
		const TArray<uint8> Result = Read(Buffer, 0, Size);
		const TArray<uint8> Before = Pattern(Size, 3);
		bool bOk = Offset + 26 <= Size && FMemory::Memcmp(Result.GetData(), Before.GetData(), Offset) == 0 && FMemory::Memcmp(Result.GetData() + Offset + 26, Before.GetData() + Offset + 26, Size - Offset - 26) == 0;
		for (uint32 Element = 0; Element < 13; ++Element)
		{
			bOk &= Result[Offset + Element * 2] == 0xFF && Result[Offset + 1 + Element * 2] == 0xFF;
		}
		return bOk;
	}

	static bool ClearStructuredBuffer()
	{
		const uint32 Size = 1024;
		FBufferRHIRef Buffer = CreateBuffer(TEXT("ClearStructured"), Size, 4, EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::UnorderedAccess);
		FUnorderedAccessViewRHIRef View = CmdList().CreateUnorderedAccessView(Buffer, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Buffer));
		CmdList().ClearUAVUint(View, FUintVector4(0xA5C3E1F7u, 0, 0, 0));
		const TArray<uint8> Result = Read(Buffer, 0, Size);
		const uint32* Words = reinterpret_cast<const uint32*>(Result.GetData());
		for (uint32 Index = 0; Index < Size / 4; ++Index)
		{
			if (Words[Index] != 0xA5C3E1F7u)
			{
				return false;
			}
		}
		return true;
	}

	static FTextureRHIRef CreateTexture(const TCHAR* Name, int32 Width, int32 Height, EPixelFormat Format, ETextureCreateFlags Flags)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(Name, Width, Height, Format)
			.SetFlags(Flags | ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::CopyDest);
		return CmdList().CreateTexture(Desc);
	}

	static TArray<FColor> Texels(int32 Width, int32 Height, uint32 Seed)
	{
		TArray<FColor> Colors;
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				Colors.Add(FColor(uint8(X * 7 + Seed), uint8(Y * 11), uint8(X ^ Y), 255));
			}
		}
		return Colors;
	}

	static bool UpdateAndCopyTexture()
	{
		const int32 Size = 37;
		FTextureRHIRef Source = CreateTexture(TEXT("UpdateSource"), Size, Size, PF_B8G8R8A8, ETextureCreateFlags::None);
		FTextureRHIRef Dest = CreateTexture(TEXT("CopyDest"), Size, Size, PF_B8G8R8A8, ETextureCreateFlags::None);
		const TArray<FColor> Colors = Texels(Size, Size, 5);
		CmdList().UpdateTexture2D(Source, 0, FUpdateTextureRegion2D(0, 0, 0, 0, Size, Size), Size * 4, reinterpret_cast<const uint8*>(Colors.GetData()));
		FRHICopyTextureInfo Copy;
		Copy.Size = FIntVector(20, 9, 1);
		Copy.SourcePosition = FIntVector(3, 4, 0);
		Copy.DestPosition = FIntVector(10, 20, 0);
		CmdList().CopyTexture(Source, Dest, Copy);

		TArray<FColor> Updated;
		CmdList().ReadSurfaceData(Source, FIntRect(0, 0, Size, Size), Updated, FReadSurfaceDataFlags());
		TArray<FColor> Copied;
		CmdList().ReadSurfaceData(Dest, FIntRect(10, 20, 30, 29), Copied, FReadSurfaceDataFlags());
		bool bOk = Updated == Colors && Copied.Num() == 20 * 9;
		for (int32 Y = 0; bOk && Y < 9; ++Y)
		{
			for (int32 X = 0; X < 20; ++X)
			{
				bOk &= Copied[Y * 20 + X] == Colors[(Y + 4) * Size + X + 3];
			}
		}
		return bOk;
	}

	static bool ClearTextureUAVs()
	{
		FTextureRHIRef Color = CreateTexture(TEXT("ClearRGBA8"), 19, 7, PF_R8G8B8A8, ETextureCreateFlags::UAV);
		FUnorderedAccessViewRHIRef ColorView = CmdList().CreateUnorderedAccessView(Color, FRHIViewDesc::CreateTextureUAV().SetDimensionFromTexture(Color));
		CmdList().ClearUAVFloat(ColorView, FVector4f(1.0f, 0.5f, 0.0f, 1.0f));
		TArray<FColor> Colors;
		CmdList().ReadSurfaceData(Color, FIntRect(0, 0, 19, 7), Colors, FReadSurfaceDataFlags());
		bool bOk = Colors.Num() == 19 * 7;
		for (const FColor& Texel : Colors)
		{
			bOk &= Texel.R == 255 && (Texel.G == 127 || Texel.G == 128) && Texel.B == 0 && Texel.A == 255;
		}

		FTextureRHIRef Uint = CreateTexture(TEXT("ClearR32Uint"), 13, 5, PF_R32_UINT, ETextureCreateFlags::UAV);
		FUnorderedAccessViewRHIRef UintView = CmdList().CreateUnorderedAccessView(Uint, FRHIViewDesc::CreateTextureUAV().SetDimensionFromTexture(Uint));
		CmdList().ClearUAVUint(UintView, FUintVector4(0xDEADBEEFu, 0, 0, 0));
		FTextureRHIRef Staging = CreateTexture(TEXT("ClearR32UintStaging"), 13, 5, PF_R32_UINT, ETextureCreateFlags::CPUReadback);
		CmdList().CopyTexture(Uint, Staging, FRHICopyTextureInfo());
		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("ClearTextureFence"));
		CmdList().WriteGPUFence(Fence);
		void* Data = nullptr;
		int32 Pitch = 0;
		int32 Height = 0;
		CmdList().MapStagingSurface(Staging, Fence, Data, Pitch, Height);
		for (int32 Y = 0; bOk && Y < 5; ++Y)
		{
			const uint32* Row = static_cast<const uint32*>(Data) + Y * Pitch;
			for (int32 X = 0; X < 13; ++X)
			{
				bOk &= Row[X] == 0xDEADBEEFu;
			}
		}
		CmdList().UnmapStagingSurface(Staging);
		CmdList().SubmitAndBlockUntilGPUIdle();
		return bOk && Fence->Poll();
	}

	static bool StagingBufferWithFence()
	{
		const TArray<uint8> Bytes = Pattern(2048, 7);
		FBufferRHIRef Buffer = CreateBuffer(TEXT("StagingSource"), Bytes.Num(), 4, EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer);
		Write(Buffer, Bytes);
		FStagingBufferRHIRef Staging = RHICreateStagingBuffer();
		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("StagingFence"));
		CmdList().CopyToStagingBuffer(Buffer, Staging, 512, 1024);
		CmdList().WriteGPUFence(Fence);
		const void* Data = CmdList().LockStagingBuffer(Staging, Fence, 0, 1024);
		const bool bOk = Data && FMemory::Memcmp(Data, Bytes.GetData() + 512, 1024) == 0;
		CmdList().UnlockStagingBuffer(Staging);
		CmdList().SubmitAndBlockUntilGPUIdle();
		return bOk && Fence->Poll();
	}

	static const ANSICHAR GatherWgsl[] = R"(
struct UEGatherWords {
  d : array<u32>,
}

@group(0u) @binding(0u) var<storage, read> ue_heap0 : UEGatherWords;
@group(0u) @binding(1u) var<storage, read> ue_heap1 : UEGatherWords;

struct UEGatherRanges {
  r : array<vec4<u32>, 3>,
}

@group(0u) @binding(2u) var<uniform> ue_gather_ranges : UEGatherRanges;
@group(0u) @binding(3u) var<storage, read_write> Output : UEGatherWords;
const ue_tb_fmt_1 : u32 = 0x00000014u;

fn ue_heap_word(h : u32, a : u32) -> u32 {
  var w = 0u;
  switch (h) {
    case 1u: {
      w = ue_heap1.d[a];
    }
    default: {
      w = ue_heap0.d[a];
    }
  }
  return w;
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) id : vec3<u32>) {
  for (var s = 0u; s < 3u; s = (s + 1u)) {
    let r = ue_gather_ranges.r[s];
    Output.d[((s * 64u) + id.x)] = select(0xFFFFFFFFu, ue_heap_word(r.x, (r.y + id.x)), (id.x < r.z));
  }
  if (id.x == 0u) {
    Output.d[192u] = ue_tb_fmt_1;
  }
}
)";

	// Three gathered read-only buffers through two heaps, as the shader format writes a stage over its storage buffer budget.
	// The third is a typed buffer made for four 32-bit floats (format constant ue_tb_fmt_1, its typed-buffer slot, apart from
	// its gather slot 2); bound as an R32_UINT view, the RHI makes a module with that format in the constant.
	static FComputeShaderRHIRef CreateGatherShader()
	{
		TArray<FWebShaderBinding> Bindings;
		for (uint8 Slot = 0; Slot < 3; ++Slot)
		{
			FWebShaderBinding& Gathered = Bindings.AddDefaulted_GetRef();
			Gathered.Binding = uint8(10 + Slot);
			Gathered.Kind = EWebBindingKind::StorageBuffer;
			Gathered.BufferKind = EWebBufferKind::ReadOnlyStorage;
			Gathered.Flags = EWebBindingFlags::Gathered;
			Gathered.UEIndex = Slot;
			Gathered.GatherSlot = Slot;
			if (Slot == 2)
			{
				const FAnsiStringView Constant = "const ue_tb_fmt_1 : u32 = ";
				Gathered.Flags |= EWebBindingFlags::TypedBuffer;
				Gathered.TypedBufferSlot = 1;
				Gathered.StorageFormatOffset = uint32(FAnsiStringView(GatherWgsl).Find(Constant) + Constant.Len());
				Gathered.StorageFormatLength = uint8(UE::WebShaderCode::TypedBufferFormatLiteralLength);
			}
		}
		for (uint8 Heap = 0; Heap < 2; ++Heap)
		{
			FWebShaderBinding& Entry = Bindings.AddDefaulted_GetRef();
			Entry.Binding = Heap;
			Entry.Kind = EWebBindingKind::StorageBuffer;
			Entry.BufferKind = EWebBufferKind::ReadOnlyStorage;
			Entry.Flags = EWebBindingFlags::GatherHeap;
			Entry.UEIndex = MAX_uint16;
			Entry.GatherSlot = Heap;
		}
		FWebShaderBinding& Ranges = Bindings.AddDefaulted_GetRef();
		Ranges.Binding = 2;
		Ranges.Kind = EWebBindingKind::UniformBuffer;
		Ranges.BufferKind = EWebBufferKind::Uniform;
		Ranges.Flags = EWebBindingFlags::GatherRanges;
		Ranges.UEIndex = MAX_uint16;
		Ranges.MinBindingSize = 48;
		FWebShaderBinding& Output = Bindings.AddDefaulted_GetRef();
		Output.Binding = 3;
		Output.Kind = EWebBindingKind::StorageBuffer;
		Output.BufferKind = EWebBufferKind::Storage;
		Output.UEIndex = 0;

		TArray<uint8> ResourceTable;
		{
			FMemoryWriter Ar(ResourceTable);
			FShaderResourceTable Table;
			Ar << Table;
		}
		FWebShaderCodeDesc Desc;
		Desc.Stage = EWebShaderStage::Compute;
		Desc.WorkgroupSize[0] = 64;
		Desc.Bindings = Bindings;
		Desc.EntryPoint = "main";
		Desc.Code = FAnsiStringView(GatherWgsl);
		Desc.ResourceTable = ResourceTable;
		TArray<uint8> Code = WriteWebShaderCode(Desc);
		const int32 OptionalDataSize = sizeof(int32);
		Code.Append(reinterpret_cast<const uint8*>(&OptionalDataSize), sizeof(OptionalDataSize));
		return RHICreateComputeShader(Code, FShaderHash());
	}

	static FBufferRHIRef CreateWords(const TCHAR* Name, uint32 NumWords, uint32 Base, EBufferUsageFlags Usage, bool bTyped = false)
	{
		FBufferRHIRef Buffer = CreateBuffer(Name, NumWords * 4, bTyped ? 0 : 4, Usage | (bTyped ? EBufferUsageFlags::VertexBuffer : EBufferUsageFlags::StructuredBuffer) | EBufferUsageFlags::ShaderResource);
		TArray<uint32> Words;
		for (uint32 Index = 0; Index < NumWords; ++Index)
		{
			Words.Add(Base + Index);
		}
		Write(Buffer, MakeArrayView(reinterpret_cast<const uint8*>(Words.GetData()), Words.Num() * 4));
		return Buffer;
	}

	// Binds the pipeline directly: the pipeline state cache reads data-driven platform info, which this program has no ini for in the browser
	static void DispatchGather(FRHIComputeShader* Shader, TConstArrayView<FRHIBuffer*> Sources, FRHIUnorderedAccessView* Output)
	{
		FComputePipelineStateRHIRef Pipeline = RHICreateComputePipelineState(FComputePipelineStateInitializer(Shader));
		CmdList().EnqueueLambda([Pipeline](FRHICommandListImmediate& RHICmdList)
		{
			RHICmdList.GetComputeContext().RHISetComputePipelineState(Pipeline);
		});
		FRHIBatchedShaderParameters& Parameters = CmdList().GetScratchShaderParameters();
		TArray<FShaderResourceViewRHIRef> Views;
		for (int32 Index = 0; Index < Sources.Num(); ++Index)
		{
			Views.Add(!EnumHasAnyFlags(Sources[Index]->GetUsage(), EBufferUsageFlags::StructuredBuffer)
				? CmdList().CreateShaderResourceView(Sources[Index], FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT))
				: CmdList().CreateShaderResourceView(Sources[Index], FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Sources[Index])));
			Parameters.SetShaderResourceViewParameter(Index, Views.Last());
		}

		Parameters.SetUAVParameter(0, Output);
		CmdList().SetBatchedShaderParameters(Shader, Parameters);
		CmdList().DispatchComputeShader(1, 1, 1);
	}

	static bool GatherOutputMatches(FRHIBuffer* Output)
	{
		const TArray<uint8> Result = Read(Output, 0, (3 * 64 + 1) * 4);
		const uint32* Words = reinterpret_cast<const uint32*>(Result.GetData());
		bool bOk = Words[192] == UE::WebShaderCode::MakeTypedBufferFormat(1, EWebTypedBufferComponentSize::Bits32, EWebTypedBufferComponentKind::Uint);
		for (uint32 Index = 0; Index < 64; ++Index)
		{
			bOk &= Words[Index] == 0x1000 + Index;
			bOk &= Words[64 + Index] == (Index < 32 ? 0x2000 + Index : 0xFFFFFFFFu);
			bOk &= Words[128 + Index] == 0x3000 + Index;
		}

		return bOk;
	}

	// Two pooled buffers share a heap and a buffer outside the pool takes the other; a fourth GPU buffer cannot fit and the
	// dispatch is skipped rather than reading the wrong data
	static bool GatherHeaps()
	{
		FComputeShaderRHIRef Shader = CreateGatherShader();
		FBufferRHIRef PooledA = CreateWords(TEXT("GatherPooledA"), 64, 0x1000, EBufferUsageFlags::None);
		FBufferRHIRef PooledB = CreateWords(TEXT("GatherPooledB"), 32, 0x2000, EBufferUsageFlags::None);
		const bool bTyped = true;
		FBufferRHIRef Dedicated = CreateWords(TEXT("GatherDedicated"), 64, 0x3000, EBufferUsageFlags::UnorderedAccess, bTyped);
		FBufferRHIRef Extra = CreateWords(TEXT("GatherExtra"), 64, 0x4000, EBufferUsageFlags::UnorderedAccess, bTyped);
		FBufferRHIRef Output = CreateBuffer(TEXT("GatherOutput"), (3 * 64 + 1) * 4, 4, EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::UnorderedAccess);
		FUnorderedAccessViewRHIRef OutputView = CmdList().CreateUnorderedAccessView(Output, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Output));

		DispatchGather(Shader, { PooledA, PooledB, Dedicated }, OutputView);
		bool bOk = GatherOutputMatches(Output);
		CmdList().ClearUAVUint(OutputView, FUintVector4(0xDEADBEEFu, 0, 0, 0));
		DispatchGather(Shader, { PooledA, Dedicated, Extra }, OutputView);
		const TArray<uint8> Result = Read(Output, 0, 3 * 64 * 4);
		const uint32* Words = reinterpret_cast<const uint32*>(Result.GetData());
		for (uint32 Index = 0; Index < 3 * 64; ++Index)
		{
			bOk &= Words[Index] == 0xDEADBEEFu;
		}

		return bOk;
	}

	// A dispatch after a submit, with nothing bound again, uses the pipeline and resources bound before it
	static bool BindingsSurviveSubmit()
	{
		FComputeShaderRHIRef Shader = CreateGatherShader();
		FBufferRHIRef PooledA = CreateWords(TEXT("SurvivePooledA"), 64, 0x1000, EBufferUsageFlags::None);
		FBufferRHIRef PooledB = CreateWords(TEXT("SurvivePooledB"), 32, 0x2000, EBufferUsageFlags::None);
		const bool bTyped = true;
		FBufferRHIRef Dedicated = CreateWords(TEXT("SurviveDedicated"), 64, 0x3000, EBufferUsageFlags::UnorderedAccess, bTyped);
		FBufferRHIRef Output = CreateBuffer(TEXT("SurviveOutput"), (3 * 64 + 1) * 4, 4, EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::UnorderedAccess);
		FUnorderedAccessViewRHIRef OutputView = CmdList().CreateUnorderedAccessView(Output, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Output));

		DispatchGather(Shader, { PooledA, PooledB, Dedicated }, OutputView);
		const bool bFirst = GatherOutputMatches(Output);
		Write(Output, TArray<uint8>(Pattern((3 * 64 + 1) * 4, 7)));
		CmdList().SubmitAndBlockUntilGPUIdle();
		CmdList().DispatchComputeShader(1, 1, 1);
		return bFirst && GatherOutputMatches(Output);
	}

	static FRHICommandList* BeginDeferredList()
	{
		FRHICommandList* List = new FRHICommandList(FRHIGPUMask::All());
		List->SwitchPipeline(ERHIPipeline::Graphics);
		return List;
	}

	static void SubmitDeferredList(FRHICommandList* List)
	{
		List->FinishRecording();
		CmdList().QueueAsyncCommandListSubmit(List);
		CmdList().SubmitAndBlockUntilGPUIdle();
	}

	// The second write begins before the first is recorded: the first must not signal the fence
	static bool FenceRewrittenBeforeRecording()
	{
		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("RewrittenFence"));
		FRHICommandList* First = BeginDeferredList();
		First->WriteGPUFence(Fence);
		FRHICommandList* Second = BeginDeferredList();
		Second->WriteGPUFence(Fence);

		SubmitDeferredList(First);
		const bool bFirstIgnored = !Fence->Poll();
		SubmitDeferredList(Second);
		return bFirstIgnored && Fence->Poll();
	}

	// The write is recorded but not yet submitted when the wait starts: the wait returns once the write completes
	static bool FenceWaitBeforeSubmit()
	{
		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("WaitBeforeSubmitFence"));
		CmdList().WriteGPUFence(Fence);
		Fence->Wait(CmdList(), FRHIGPUMask::All());
		return Fence->Poll();
	}

	static const ANSICHAR FullScreenWgsl[] = R"(
@vertex
fn main(@builtin(vertex_index) v : u32) -> @builtin(position) vec4<f32> {
  return vec4<f32>(f32(v & 1u) * 4.0 - 1.0, f32(v >> 1u) * 4.0 - 1.0, 0.0, 1.0);
}
)";

	static const ANSICHAR CopyTexelWgsl[] = R"(
@group(1u) @binding(0u) var Source : texture_2d<f32>;

@fragment
fn main() -> @location(0) vec4<f32> {
  return textureLoad(Source, vec2<i32>(0, 0), 0);
}
)";

	static const ANSICHAR AddTexelsWgsl[] = R"(
@group(1u) @binding(0u) var Source : texture_2d<f32>;
@group(1u) @binding(1u) var Extra : texture_2d<f32>;

@fragment
fn main() -> @location(0) vec4<f32> {
  return textureLoad(Source, vec2<i32>(0, 0), 0) + textureLoad(Extra, vec2<i32>(0, 0), 0);
}
)";

	static const ANSICHAR WhiteWgsl[] = R"(
@fragment
fn main() -> @location(0) vec4<f32> {
  return vec4<f32>(1.0, 1.0, 1.0, 1.0);
}
)";

	static const ANSICHAR UintWgsl[] = R"(
@fragment
fn main() -> @location(0) vec4<u32> {
  return vec4<u32>(0x1234u, 0u, 0u, 1u);
}
)";

	static const ANSICHAR DepthGradientWgsl[] = R"(
@vertex
fn main(@builtin(vertex_index) v : u32) -> @builtin(position) vec4<f32> {
  let p = vec2<f32>(f32(v & 1u) * 4.0 - 1.0, f32(v >> 1u) * 4.0 - 1.0);
  return vec4<f32>(p, (p.x + 1.0) / 64.0 + (p.y + 1.0) / 4.0, 1.0);
}
)";

	static TArray<uint8> MakeShaderCode(EWebShaderStage Stage, const ANSICHAR* Wgsl, TConstArrayView<FWebShaderBinding> Bindings, TConstArrayView<FWebStageVariable> Outputs)
	{
		TArray<uint8> ResourceTable;
		{
			FMemoryWriter Ar(ResourceTable);
			FShaderResourceTable Table;
			Ar << Table;
		}

		FWebShaderCodeDesc Desc;
		Desc.Stage = Stage;
		Desc.Bindings = Bindings;
		Desc.StageOutputs = Outputs;
		Desc.EntryPoint = "main";
		Desc.Code = FAnsiStringView(Wgsl);
		Desc.ResourceTable = ResourceTable;
		TArray<uint8> Code = WriteWebShaderCode(Desc);
		const int32 OptionalDataSize = sizeof(int32);
		Code.Append(reinterpret_cast<const uint8*>(&OptionalDataSize), sizeof(OptionalDataSize));
		return Code;
	}

	// Sampled 2D float textures at UE SRV indices 0 and up, one per @binding
	static FPixelShaderRHIRef CreateTexelShader(const ANSICHAR* Wgsl, TConstArrayView<uint16> SRVIndices)
	{
		TArray<FWebShaderBinding> Bindings;
		for (int32 Index = 0; Index < SRVIndices.Num(); ++Index)
		{
			FWebShaderBinding& Binding = Bindings.AddDefaulted_GetRef();
			Binding.Group = 1;
			Binding.Binding = uint8(Index);
			Binding.Kind = EWebBindingKind::SampledTexture;
			Binding.UEIndex = SRVIndices[Index];
			Binding.ViewDimension = EWebTextureViewDimension::D2;
			Binding.SampleType = EWebTextureSampleType::Float;
		}

		FWebStageVariable Output;
		return RHICreatePixelShader(MakeShaderCode(EWebShaderStage::Pixel, Wgsl, Bindings, MakeArrayView(&Output, 1)), FShaderHash());
	}

	static FTextureRHIRef CreateSolidTexture(const TCHAR* Name, FColor Color)
	{
		FTextureRHIRef Texture = CreateTexture(Name, 1, 1, PF_B8G8R8A8, ETextureCreateFlags::None);
		CmdList().UpdateTexture2D(Texture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 1, 1), 4, reinterpret_cast<const uint8*>(&Color));
		return Texture;
	}

	static FGraphicsPipelineStateRHIRef CreateTexelPipeline(FRHIVertexShader* VS, FRHIPixelShader* PS, EPixelFormat Format = PF_R8G8B8A8, FRHIBlendState* Blend = nullptr)
	{
		FGraphicsPipelineStateInitializer Initializer;
		Initializer.BoundShaderState.VertexShaderRHI = VS;
		Initializer.BoundShaderState.PixelShaderRHI = PS;
		Initializer.BlendState = Blend;
		Initializer.PrimitiveType = PT_TriangleList;
		Initializer.RenderTargetsEnabled = 1;
		Initializer.RenderTargetFormats[0] = Format;
		Initializer.NumSamples = 1;
		return RHICreateGraphicsPipelineState(Initializer);
	}

	static void SetTexelPipeline(FRHICommandList& List, FRHIGraphicsPipelineState* Pipeline, int32 ViewportSize = 4)
	{
		List.SetViewport(0, 0, 0, float(ViewportSize), float(ViewportSize), 1);
		List.EnqueueLambda([Pipeline = FGraphicsPipelineStateRHIRef(Pipeline)](FRHICommandListBase& RHICmdList)
		{
			const uint32 StencilRef = 0;
			const bool bApplyAdditionalState = false;
			RHICmdList.GetContext().RHISetGraphicsPipelineState(Pipeline, StencilRef, bApplyAdditionalState);
		});
	}

	static void DrawTexels(FRHITexture* Target, FRHIVertexShader* VS, FRHIPixelShader* PS, TConstArrayView<TPair<uint16, FRHIShaderResourceView*>> Views, int32 NumDraws, FRHIBlendState* Blend = nullptr)
	{
		FGraphicsPipelineStateRHIRef Pipeline = CreateTexelPipeline(VS, PS, Target->GetFormat(), Blend);
		CmdList().BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Clear_Store), TEXT("WebRHITestsTexels"));
		SetTexelPipeline(CmdList(), Pipeline);
		if (Views.Num() > 0)
		{
			FRHIBatchedShaderParameters& Parameters = CmdList().GetScratchShaderParameters();
			for (const TPair<uint16, FRHIShaderResourceView*>& View : Views)
			{
				Parameters.SetShaderResourceViewParameter(View.Key, View.Value);
			}

			CmdList().SetBatchedShaderParameters(PS, Parameters);
		}

		for (int32 Draw = 0; Draw < NumDraws; ++Draw)
		{
			CmdList().DrawPrimitive(0, 1, 1);
		}

		CmdList().EndRenderPass();
	}

	static FColor ReadTexel(FRHITexture* Target)
	{
		TArray<FColor> Texels;
		CmdList().ReadSurfaceData(Target, FIntRect(0, 0, 1, 1), Texels, FReadSurfaceDataFlags());
		return Texels.Num() == 1 ? Texels[0] : FColor(0, 0, 0, 0);
	}

	static FTextureRHIRef CreateTexelTarget(EPixelFormat Format = PF_R8G8B8A8)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("TexelsTarget"), 4, 4, Format)
			.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::RTV)
			.SetClearValue(FClearValueBinding::Black);
		return CmdList().CreateTexture(Desc);
	}

	static FVertexShaderRHIRef CreateFullScreenShader()
	{
		return RHICreateVertexShader(MakeShaderCode(EWebShaderStage::Vertex, FullScreenWgsl, {}, {}), FShaderHash());
	}

	static FShaderResourceViewRHIRef CreateTexelView(FRHITexture* Texture)
	{
		return CmdList().CreateShaderResourceView(Texture, FRHIViewDesc::CreateTextureSRV().SetDimensionFromTexture(Texture));
	}

	// A view the next pipeline doesn't read is released after a submit; two draws after it touch only what they read
	static bool ReleasedUnreadView()
	{
		FTextureRHIRef Target = CreateTexelTarget();
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef AddTexels = CreateTexelShader(AddTexelsWgsl, { 0, 7 });
		FPixelShaderRHIRef CopyTexel = CreateTexelShader(CopyTexelWgsl, { 0 });
		FTextureRHIRef Source = CreateSolidTexture(TEXT("TexelsSource"), FColor(40, 80, 120, 255));
		FShaderResourceViewRHIRef SourceView = CreateTexelView(Source);
		{
			FTextureRHIRef Extra = CreateSolidTexture(TEXT("TexelsExtra"), FColor(10, 20, 30, 0));
			FShaderResourceViewRHIRef ExtraView = CreateTexelView(Extra);
			DrawTexels(Target, VS, AddTexels, { { uint16(0), SourceView.GetReference() }, { uint16(7), ExtraView.GetReference() } }, 1);
		}

		const FColor Added = ReadTexel(Target);
		CmdList().ImmediateFlush(EImmediateFlushType::FlushRHIThreadFlushResources);
		CmdList().SubmitAndBlockUntilGPUIdle();

		const int32 NumDraws = 2;
		DrawTexels(Target, VS, CopyTexel, {}, NumDraws);
		return Added == FColor(50, 100, 150, 255) && ReadTexel(Target) == FColor(40, 80, 120, 255);
	}

	// A 2D view of an array texture, with no array range, reads the first slice
	static bool Texture2DViewOfArray()
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2DArray(TEXT("ViewedArray"), 1, 1, 3, PF_B8G8R8A8)
			.SetFlags(ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::CopyDest);
		FTextureRHIRef Array = CmdList().CreateTexture(Desc);
		FTextureRHIRef Source = CreateSolidTexture(TEXT("ViewedArraySource"), FColor(30, 60, 90, 255));
		CmdList().CopyTexture(Source, Array, FRHICopyTextureInfo());
		FShaderResourceViewRHIRef View = CmdList().CreateShaderResourceView(Array, FRHIViewDesc::CreateTextureSRV().SetDimension(ETextureDimension::Texture2D));

		FTextureRHIRef Target = CreateTexelTarget();
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef CopyTexel = CreateTexelShader(CopyTexelWgsl, { 0 });
		DrawTexels(Target, VS, CopyTexel, { { uint16(0), View.GetReference() } }, 1);
		return ReadTexel(Target) == FColor(30, 60, 90, 255);
	}

	// An upload to an attachment after its pass begins, before any draw, lands after the pass's clear
	static bool UploadBeforePassLoad()
	{
		FTextureRHIRef Target = CreateTexelTarget();
		const FColor Color(90, 140, 90, 255);
		CmdList().BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Clear_Store), TEXT("WebRHITestsUpload"));
		CmdList().UpdateTexture2D(Target, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 1, 1), 4, reinterpret_cast<const uint8*>(&Color));
		CmdList().EndRenderPass();
		TArray<FColor> Texels;
		CmdList().ReadSurfaceData(Target, FIntRect(0, 0, 2, 1), Texels, FReadSurfaceDataFlags());
		return Texels.Num() == 2 && Texels[0] == Color && Texels[1] == FColor::Black;
	}

	// The staging copy starts at an offset that isn't a multiple of 4: the lock returns the bytes from that offset
	static bool StagingBufferUnalignedOffset()
	{
		const TArray<uint8> Bytes = Pattern(2048, 9);
		FBufferRHIRef Buffer = CreateBuffer(TEXT("StagingUnaligned"), Bytes.Num(), 4, EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer);
		Write(Buffer, Bytes);
		FStagingBufferRHIRef Staging = RHICreateStagingBuffer();
		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("StagingUnalignedFence"));
		CmdList().CopyToStagingBuffer(Buffer, Staging, 517, 1001);
		CmdList().WriteGPUFence(Fence);
		const void* Data = CmdList().LockStagingBuffer(Staging, Fence, 0, 1001);
		const bool bOk = Data && FMemory::Memcmp(Data, Bytes.GetData() + 517, 1001) == 0;
		CmdList().UnlockStagingBuffer(Staging);
		return bOk;
	}

	static bool BlocksIntoCompressed(EPixelFormat BlockFormat, EPixelFormat CompressedFormat)
	{
		const int32 BlockBytes = GPixelFormats[BlockFormat].BlockBytes;
		const int32 SourceBlocks = 4;
		const int32 DestBlocks = 4;
		const int32 DestSize = DestBlocks * 4;
		const FRHITextureCreateDesc SourceDesc = FRHITextureCreateDesc::Create2DArray(TEXT("ShaderWrittenBlocks"), SourceBlocks, SourceBlocks, 2, BlockFormat)
			.SetFlags(ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::CopyDest);
		FTextureRHIRef Source = CmdList().CreateTexture(SourceDesc);
		FTextureRHIRef OtherUpload = CreateTexture(TEXT("OtherSliceUpload"), SourceBlocks, SourceBlocks, BlockFormat, ETextureCreateFlags::None);
		FTextureRHIRef BlocksUpload = CreateTexture(TEXT("BlocksUpload"), SourceBlocks, SourceBlocks, BlockFormat, ETextureCreateFlags::None);
		FTextureRHIRef Dest = CreateTexture(TEXT("CompressedDest"), DestSize, DestSize, CompressedFormat, ETextureCreateFlags::None);
		FTextureRHIRef Readback = CreateTexture(TEXT("CompressedReadback"), DestSize, DestSize, CompressedFormat, ETextureCreateFlags::CPUReadback);
		const FUpdateTextureRegion2D UploadRegion(0, 0, 0, 0, SourceBlocks, SourceBlocks);
		const TArray<uint8> OtherSlice = Pattern(SourceBlocks * SourceBlocks * BlockBytes, 5);
		const TArray<uint8> Blocks = Pattern(SourceBlocks * SourceBlocks * BlockBytes, 11);
		CmdList().UpdateTexture2D(OtherUpload, 0, UploadRegion, SourceBlocks * BlockBytes, OtherSlice.GetData());
		CmdList().CopyTexture(OtherUpload, Source, FRHICopyTextureInfo());

		FRHICopyTextureInfo IntoSlice1;
		IntoSlice1.DestSliceIndex = 1;
		CmdList().UpdateTexture2D(BlocksUpload, 0, UploadRegion, SourceBlocks * BlockBytes, Blocks.GetData());
		CmdList().CopyTexture(BlocksUpload, Source, IntoSlice1);

		FRHICopyTextureInfo Copy;
		Copy.Size = FIntVector(2, 2, 1);
		Copy.SourceSliceIndex = 1;
		Copy.SourcePosition = FIntVector(1, 1, 0);
		Copy.DestPosition = FIntVector(8, 4, 0);
		CmdList().CopyTexture(Source, Dest, Copy);
		CmdList().CopyTexture(Dest, Readback, FRHICopyTextureInfo());

		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("CompressedReadbackFence"));
		CmdList().WriteGPUFence(Fence);
		CmdList().ImmediateFlush(EImmediateFlushType::FlushRHIThread);
		void* Data = nullptr;
		int32 PitchInBlocks = 0;
		int32 Height = 0;
		CmdList().MapStagingSurface(Readback, Fence, Data, PitchInBlocks, Height);
		if (!Data)
		{
			return false;
		}

		const uint8* Bytes = static_cast<const uint8*>(Data);
		bool bOk = true;
		for (int32 Y = 0; Y < DestBlocks; ++Y)
		{
			for (int32 X = 0; X < DestBlocks; ++X)
			{
				const uint8* Got = Bytes + (Y * PitchInBlocks + X) * BlockBytes;
				const bool bCopied = X >= 2 && Y >= 1 && Y < 3;
				if (bCopied)
				{
					const uint8* Want = Blocks.GetData() + (Y * SourceBlocks + X - 1) * BlockBytes;
					bOk &= FMemory::Memcmp(Got, Want, BlockBytes) == 0;
					continue;
				}

				for (int32 Index = 0; Index < BlockBytes; ++Index)
				{
					bOk &= Got[Index] == 0;
				}
			}
		}

		CmdList().UnmapStagingSurface(Readback);
		return bOk;
	}

	static bool UncompressedBlocksIntoBC()
	{
		if (!GPixelFormats[PF_DXT1].Supported || !GPixelFormats[PF_DXT5].Supported)
		{
			UE_LOGF(LogWebRHITests, Display, "UncompressedBlocksIntoBC: skipped, the adapter has no BC texture support");
			return true;
		}

		return BlocksIntoCompressed(PF_R32G32_UINT, PF_DXT1) && BlocksIntoCompressed(PF_R32G32B32A32_UINT, PF_DXT5);
	}

	static void RecordOcclusionQuery(FRHICommandList& List, FRHITexture* Target, FRHIRenderQuery* Query, FRHIGraphicsPipelineState* Pipeline, int32 NumDraws)
	{
		FRHIRenderPassInfo PassInfo(Target, ERenderTargetActions::Clear_Store);
		PassInfo.NumOcclusionQueries = 1;
		List.BeginRenderPass(PassInfo, TEXT("WebRHITestsQuery"));
		SetTexelPipeline(List, Pipeline);
		List.BeginRenderQuery(Query);
		for (int32 Draw = 0; Draw < NumDraws; ++Draw)
		{
			List.DrawPrimitive(0, 1, 1);
		}

		List.EndRenderQuery(Query);
		List.EndRenderPass();
	}

	// The second use begins before the first is recorded: the first use's result (no draw) must not read as the second's (one draw)
	static bool QueryReusedBeforeRecording()
	{
		FTextureRHIRef Target = CreateTexelTarget();
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef White = CreateTexelShader(WhiteWgsl, {});
		FGraphicsPipelineStateRHIRef Pipeline = CreateTexelPipeline(VS, White);
		FRenderQueryRHIRef Query = RHICreateRenderQuery(RQT_Occlusion);
		FRHICommandList* First = BeginDeferredList();
		RecordOcclusionQuery(*First, Target, Query, Pipeline, 0);
		FRHICommandList* Second = BeginDeferredList();
		RecordOcclusionQuery(*Second, Target, Query, Pipeline, 1);

		uint64 Result = 0;
		const bool bWait = true;
		SubmitDeferredList(First);
		const bool bFirstIgnored = !RHIGetRenderQueryResult(Query, Result, bWait);
		SubmitDeferredList(Second);
		const bool bSecondReady = RHIGetRenderQueryResult(Query, Result, bWait);
		return bFirstIgnored && bSecondReady && Result != 0;
	}

	// The supplied mips are the texture's first mips, as a streamed-in texture creates them
	static bool AsyncCreatedTextureMips()
	{
		TArray<FColor> Mip0 = Texels(8, 8, 3);
		TArray<FColor> Mip1 = Texels(4, 4, 90);
		void* InitialMipData[] = { Mip0.GetData(), Mip1.GetData() };
		FGraphEventRef CompletionEvent;
		FTextureRHIRef Texture = GDynamicRHI->RHIAsyncCreateTexture2D(8, 8, PF_B8G8R8A8, 4, ETextureCreateFlags::ShaderResource, ERHIAccess::SRVMask, InitialMipData, 2, TEXT("AsyncCreated"), CompletionEvent);

		TArray<FColor> Read0;
		CmdList().ReadSurfaceData(Texture, FIntRect(0, 0, 8, 8), Read0, FReadSurfaceDataFlags());
		FReadSurfaceDataFlags Mip1Flags;
		Mip1Flags.SetMip(1);
		TArray<FColor> Read1;
		CmdList().ReadSurfaceData(Texture, FIntRect(0, 0, 4, 4), Read1, Mip1Flags);
		return Read0 == Mip0 && Read1 == Mip1;
	}

	static bool MultisampledReadback()
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("MultisampledTarget"), 6, 3, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::RenderTargetable)
			.SetNumSamples(4)
			.SetInitialState(ERHIAccess::RTV)
			.SetClearValue(FClearValueBinding(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f)));
		FTextureRHIRef Target = CmdList().CreateTexture(Desc);
		CmdList().BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Clear_Store), TEXT("WebRHITestsMultisampled"));
		CmdList().EndRenderPass();

		TArray<FColor> Colors;
		CmdList().ReadSurfaceData(Target, FIntRect(0, 0, 6, 3), Colors, FReadSurfaceDataFlags());
		bool bOk = Colors.Num() == 6 * 3;
		for (const FColor& Texel : Colors)
		{
			bOk &= Texel == FColor(0, 255, 0, 255);
		}

		return bOk;
	}

	static TArray<uint32> ReadStagingWords(FRHITexture* Staging, int32 Width, int32 Height)
	{
		FGPUFenceRHIRef Fence = RHICreateGPUFence(TEXT("StagingWordsFence"));
		CmdList().WriteGPUFence(Fence);
		void* Data = nullptr;
		int32 Pitch = 0;
		int32 MappedHeight = 0;
		CmdList().MapStagingSurface(Staging, Fence, Data, Pitch, MappedHeight);
		TArray<uint32> Words;
		if (!Data)
		{
			return Words;
		}

		for (int32 Y = 0; Y < Height; ++Y)
		{
			Words.Append(static_cast<const uint32*>(Data) + Y * Pitch, Width);
		}

		CmdList().UnmapStagingSurface(Staging);
		return Words;
	}

	static FTextureRHIRef CreateDepthGradient(const TCHAR* Name, int32 Size)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(Name, Size, Size, PF_D24)
			.SetFlags(ETextureCreateFlags::DepthStencilTargetable | ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::DSVWrite)
			.SetClearValue(FClearValueBinding::DepthOne);
		FTextureRHIRef Depth = CmdList().CreateTexture(Desc);

		FVertexShaderRHIRef VS = RHICreateVertexShader(MakeShaderCode(EWebShaderStage::Vertex, DepthGradientWgsl, {}, {}), FShaderHash());
		const bool bEnableDepthWrite = true;
		FDepthStencilStateRHIRef DepthState = RHICreateDepthStencilState(FDepthStencilStateInitializerRHI(bEnableDepthWrite, CF_Always));
		FGraphicsPipelineStateInitializer Initializer;
		Initializer.BoundShaderState.VertexShaderRHI = VS;
		Initializer.DepthStencilState = DepthState;
		Initializer.PrimitiveType = PT_TriangleList;
		Initializer.DepthStencilTargetFormat = PF_D24;
		Initializer.NumSamples = 1;
		FGraphicsPipelineStateRHIRef Pipeline = RHICreateGraphicsPipelineState(Initializer);
		CmdList().BeginRenderPass(FRHIRenderPassInfo(Depth, EDepthStencilTargetActions::ClearDepthStencil_StoreDepthStencil), TEXT("WebRHITestsDepthGradient"));
		SetTexelPipeline(CmdList(), Pipeline, Size);
		CmdList().DrawPrimitive(0, 1, 1);
		CmdList().EndRenderPass();
		return Depth;
	}

	static bool HasDistinctNeighbors(TConstArrayView<uint32> Words, int32 Width)
	{
		return Words.Num() > Width && Words[0] != Words[1] && Words[0] != Words[Width] && Words[1] != Words[Width];
	}

	// A pipeline whose blend state asks for alpha-to-coverage draws in a single-sampled pass
	static bool AlphaToCoverageSingleSample()
	{
		FWebGpuErrorCounter Errors;
		FTextureRHIRef Target = CreateTexelTarget();
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef White = CreateTexelShader(WhiteWgsl, {});
		const bool bUseAlphaToCoverage = true;
		FBlendStateRHIRef Blend = RHICreateBlendState(FBlendStateInitializerRHI(FBlendStateInitializerRHI::FRenderTarget(), bUseAlphaToCoverage));
		DrawTexels(Target, VS, White, {}, 1, Blend);
		const FColor Texel = ReadTexel(Target);
		return Texel == FColor::White && Errors.GetNumWhenIdle() == 0;
	}

	// Additive blending into an integer target, which WebGPU never blends: two draws leave the shader's value
	static bool BlendIntoIntegerTarget()
	{
		FWebGpuErrorCounter Errors;
		FTextureRHIRef Target = CreateTexelTarget(PF_R32_UINT);
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef Uint = CreateTexelShader(UintWgsl, {});
		const FBlendStateInitializerRHI::FRenderTarget AddBlend(BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One);
		FBlendStateRHIRef Blend = RHICreateBlendState(FBlendStateInitializerRHI(AddBlend));
		const int32 NumDraws = 2;
		DrawTexels(Target, VS, Uint, {}, NumDraws, Blend);
		FTextureRHIRef Staging = CreateTexture(TEXT("BlendIntoIntegerStaging"), 4, 4, PF_R32_UINT, ETextureCreateFlags::CPUReadback);
		CmdList().CopyTexture(Target, Staging, FRHICopyTextureInfo());
		const TArray<uint32> Words = ReadStagingWords(Staging, 4, 4);
		bool bOk = Words.Num() == 4 * 4;
		for (const uint32 Word : Words)
		{
			bOk &= Word == 0x1234u;
		}

		return bOk && Errors.GetNumWhenIdle() == 0;
	}

	// A depth sub-rectangle copied into a CPUReadback texture holds the same texels as a copy of the whole texture
	static bool DepthSubRectangleReadback()
	{
		FWebGpuErrorCounter Errors;
		const int32 Size = 16;
		const int32 RectSize = 8;
		const int32 RectOrigin = 4;
		FTextureRHIRef Depth = CreateDepthGradient(TEXT("DepthSubRectSource"), Size);
		FTextureRHIRef Whole = CreateTexture(TEXT("DepthWholeStaging"), Size, Size, PF_D24, ETextureCreateFlags::CPUReadback);
		FTextureRHIRef Rect = CreateTexture(TEXT("DepthRectStaging"), RectSize, RectSize, PF_D24, ETextureCreateFlags::CPUReadback);
		CmdList().CopyTexture(Depth, Whole, FRHICopyTextureInfo());
		FRHICopyTextureInfo Copy;
		Copy.Size = FIntVector(RectSize, RectSize, 1);
		Copy.SourcePosition = FIntVector(RectOrigin, RectOrigin, 0);
		CmdList().CopyTexture(Depth, Rect, Copy);

		const TArray<uint32> WholeWords = ReadStagingWords(Whole, Size, Size);
		const TArray<uint32> RectWords = ReadStagingWords(Rect, RectSize, RectSize);
		if (WholeWords.Num() != Size * Size || RectWords.Num() != RectSize * RectSize)
		{
			return false;
		}

		bool bOk = HasDistinctNeighbors(WholeWords, Size);
		for (int32 Y = 0; Y < RectSize; ++Y)
		{
			for (int32 X = 0; X < RectSize; ++X)
			{
				bOk &= RectWords[Y * RectSize + X] == WholeWords[(Y + RectOrigin) * Size + X + RectOrigin];
			}
		}

		return bOk && Errors.GetNumWhenIdle() == 0;
	}

	// A partial depth-to-depth copy, which WebGPU cannot do, is skipped; the copies recorded after it still run
	static bool PartialDepthCopySkipped()
	{
		FWebGpuErrorCounter Errors;
		const int32 Size = 16;
		FTextureRHIRef Source = CreateDepthGradient(TEXT("PartialDepthSource"), Size);
		FTextureRHIRef Dest = CreateTexture(TEXT("PartialDepthDest"), Size, Size, PF_D24, ETextureCreateFlags::None);
		FTextureRHIRef SourceStaging = CreateTexture(TEXT("PartialDepthSourceStaging"), Size, Size, PF_D24, ETextureCreateFlags::CPUReadback);
		FTextureRHIRef DestStaging = CreateTexture(TEXT("PartialDepthDestStaging"), Size, Size, PF_D24, ETextureCreateFlags::CPUReadback);
		FRHICopyTextureInfo Partial;
		Partial.Size = FIntVector(8, 8, 1);
		Partial.SourcePosition = FIntVector(4, 4, 0);
		Partial.DestPosition = FIntVector(2, 2, 0);
		CmdList().CopyTexture(Source, Dest, Partial);
		CmdList().CopyTexture(Source, Dest, FRHICopyTextureInfo());
		CmdList().CopyTexture(Source, SourceStaging, FRHICopyTextureInfo());
		CmdList().CopyTexture(Dest, DestStaging, FRHICopyTextureInfo());

		const TArray<uint32> SourceWords = ReadStagingWords(SourceStaging, Size, Size);
		const TArray<uint32> DestWords = ReadStagingWords(DestStaging, Size, Size);
		const bool bOk = SourceWords.Num() == Size * Size && HasDistinctNeighbors(SourceWords, Size) && DestWords == SourceWords;
		return bOk && Errors.GetNumWhenIdle() == 0;
	}

	// Initial data and an update for a depth32float texture, which WebGPU cannot copy from a buffer, are skipped; a later upload lands
	static bool DepthUploadSkipped()
	{
		FWebGpuErrorCounter Errors;
		TArray<float> Depths;
		Depths.Init(0.5f, 4 * 4);
		void* InitialMipData[] = { Depths.GetData() };
		FGraphEventRef CompletionEvent;
		FTextureRHIRef Depth = GDynamicRHI->RHIAsyncCreateTexture2D(4, 4, PF_D24, 1, ETextureCreateFlags::ShaderResource, ERHIAccess::SRVMask, InitialMipData, 1, TEXT("DepthInitialData"), CompletionEvent);
		CmdList().UpdateTexture2D(Depth, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 4, 4), 4 * sizeof(float), reinterpret_cast<const uint8*>(Depths.GetData()));
		const FColor Color(20, 120, 220, 255);
		FTextureRHIRef After = CreateSolidTexture(TEXT("AfterDepthUpload"), Color);
		const FColor Texel = ReadTexel(After);
		return Texel == Color && Errors.GetNumWhenIdle() == 0;
	}

	// Surface reads of a format the RHI cannot decode return no texels
	static bool UndecodableSurfaceReadEmpty()
	{
		FWebGpuErrorCounter Errors;
		const FIntRect Rect(0, 0, 4, 4);
		FTextureRHIRef Texture = CreateTexture(TEXT("UndecodableTexels"), 4, 4, PF_R16G16B16A16_UINT, ETextureCreateFlags::None);
		TArray<FColor> Colors;
		CmdList().ReadSurfaceData(Texture, Rect, Colors, FReadSurfaceDataFlags());
		TArray<FLinearColor> LinearColors;
		CmdList().ReadSurfaceData(Texture, Rect, LinearColors, FReadSurfaceDataFlags());
		TArray<FFloat16Color> HalfColors;
		CmdList().ReadSurfaceFloatData(Texture, Rect, HalfColors, CubeFace_PosX, 0, 0);
		return Colors.Num() == 0 && LinearColors.Num() == 0 && HalfColors.Num() == 0 && Errors.GetNumWhenIdle() == 0;
	}

	// A surface read of multisampled depth, which WebGPU cannot resolve, returns no texels rather than zeros
	static bool UnreadableDepthReadEmpty()
	{
		FWebGpuErrorCounter Errors;
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("MultisampledDepthTexels"), 4, 4, PF_D24)
			.SetFlags(ETextureCreateFlags::DepthStencilTargetable)
			.SetNumSamples(4)
			.SetInitialState(ERHIAccess::DSVWrite)
			.SetClearValue(FClearValueBinding::DepthOne);
		FTextureRHIRef Depth = CmdList().CreateTexture(Desc);
		CmdList().BeginRenderPass(FRHIRenderPassInfo(Depth, EDepthStencilTargetActions::ClearDepthStencil_StoreDepthStencil), TEXT("WebRHITestsMultisampledDepthClear"));
		CmdList().EndRenderPass();

		TArray<FLinearColor> Texels;
		CmdList().ReadSurfaceData(Depth, FIntRect(0, 0, 4, 4), Texels, FReadSurfaceDataFlags());
		return Texels.Num() == 0 && Errors.GetNumWhenIdle() == 0;
	}

	// A two-mip copy covers the lower mip's texels from the shifted origin to the shifted end, and none when that range is empty
	static bool MipCopyFromOddOrigin()
	{
		FWebGpuErrorCounter Errors;
		TArray<FColor> SourceMip0 = Texels(8, 8, 3);
		TArray<FColor> SourceMip1 = Texels(4, 4, 90);
		TArray<FColor> DestMip0 = Texels(8, 8, 150);
		TArray<FColor> DestMip1 = Texels(4, 4, 200);
		void* SourceMips[] = { SourceMip0.GetData(), SourceMip1.GetData() };
		void* DestMips[] = { DestMip0.GetData(), DestMip1.GetData() };
		FGraphEventRef SourceEvent;
		FGraphEventRef DestEvent;
		FTextureRHIRef Source = GDynamicRHI->RHIAsyncCreateTexture2D(8, 8, PF_B8G8R8A8, 2, ETextureCreateFlags::ShaderResource, ERHIAccess::SRVMask, SourceMips, 2, TEXT("OddOriginSource"), SourceEvent);
		FTextureRHIRef Dest = GDynamicRHI->RHIAsyncCreateTexture2D(8, 8, PF_B8G8R8A8, 2, ETextureCreateFlags::ShaderResource, ERHIAccess::SRVMask, DestMips, 2, TEXT("OddOriginDest"), DestEvent);

		FRHICopyTextureInfo Copy;
		Copy.Size = FIntVector(3, 3, 1);
		Copy.SourcePosition = FIntVector(1, 1, 0);
		Copy.DestPosition = FIntVector(1, 1, 0);
		Copy.NumMips = 2;
		CmdList().CopyTexture(Source, Dest, Copy);
		FRHICopyTextureInfo EmptyAtMip1;
		EmptyAtMip1.Size = FIntVector(1, 1, 1);
		EmptyAtMip1.SourcePosition = FIntVector(6, 6, 0);
		EmptyAtMip1.DestPosition = FIntVector(6, 6, 0);
		EmptyAtMip1.NumMips = 2;
		CmdList().CopyTexture(Source, Dest, EmptyAtMip1);

		FReadSurfaceDataFlags Mip1Flags;
		Mip1Flags.SetMip(1);
		TArray<FColor> Read1;
		CmdList().ReadSurfaceData(Dest, FIntRect(0, 0, 4, 4), Read1, Mip1Flags);
		if (Read1.Num() != 4 * 4)
		{
			return false;
		}

		bool bOk = true;
		for (int32 Y = 0; Y < 4; ++Y)
		{
			for (int32 X = 0; X < 4; ++X)
			{
				const int32 Index = Y * 4 + X;
				const bool bIsCopied = X < 2 && Y < 2;
				bOk &= Read1[Index] == (bIsCopied ? SourceMip1[Index] : DestMip1[Index]);
			}
		}

		return bOk && Errors.GetNumWhenIdle() == 0;
	}

	static bool SrgbViewsOfStorageTexture()
	{
		FWebGpuErrorCounter Errors;
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("SrgbStorageTarget"), 4, 4, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV | ETextureCreateFlags::SRGB)
			.SetInitialState(ERHIAccess::RTV)
			.SetClearValue(FClearValueBinding(FLinearColor(0.5f, 0.5f, 0.5f, 1.0f)));
		FTextureRHIRef SrgbTarget = CmdList().CreateTexture(Desc);
		CmdList().BeginRenderPass(FRHIRenderPassInfo(SrgbTarget, ERenderTargetActions::Clear_Store), TEXT("WebRHITestsSrgbClear"));
		CmdList().EndRenderPass();
		CmdList().Transition(FRHITransitionInfo(SrgbTarget, ERHIAccess::RTV, ERHIAccess::SRVGraphics));
		FShaderResourceViewRHIRef View = CreateTexelView(SrgbTarget);

		FTextureRHIRef Target = CreateTexelTarget();
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef CopyTexel = CreateTexelShader(CopyTexelWgsl, { 0 });
		DrawTexels(Target, VS, CopyTexel, { { uint16(0), View.GetReference() } }, 1);
		const FColor Texel = ReadTexel(Target);
		const bool bIsDecodedFromSrgb = FMath::Abs(int32(Texel.R) - 128) <= 1 && Texel.R == Texel.G && Texel.G == Texel.B;
		return bIsDecodedFromSrgb && Errors.GetNumWhenIdle() == 0;
	}

	static bool SingleChannelUnormReadback()
	{
		const uint8 Alpha = 200;
		const uint8 Luminance = 100;
		FTextureRHIRef AlphaTexture = CreateTexture(TEXT("AlphaTexels"), 1, 1, PF_A8, ETextureCreateFlags::None);
		FTextureRHIRef LuminanceTexture = CreateTexture(TEXT("LuminanceTexels"), 1, 1, PF_L8, ETextureCreateFlags::None);
		CmdList().UpdateTexture2D(AlphaTexture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 1, 1), 1, &Alpha);
		CmdList().UpdateTexture2D(LuminanceTexture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 1, 1), 1, &Luminance);
		TArray<FColor> AlphaTexels;
		CmdList().ReadSurfaceData(AlphaTexture, FIntRect(0, 0, 1, 1), AlphaTexels, FReadSurfaceDataFlags());
		TArray<FColor> LuminanceTexels;
		CmdList().ReadSurfaceData(LuminanceTexture, FIntRect(0, 0, 1, 1), LuminanceTexels, FReadSurfaceDataFlags());
		const bool bIsAlphaRead = AlphaTexels.Num() == 1 && AlphaTexels[0] == FColor(0, 0, 0, Alpha);
		const bool bIsLuminanceRead = LuminanceTexels.Num() == 1 && LuminanceTexels[0] == FColor(Luminance, Luminance, Luminance, 255);
		return bIsAlphaRead && bIsLuminanceRead;
	}

	// An integer fragment output into a unorm target fails pipeline creation on the device; the pipeline state is still returned,
	// and a later draw with a valid pipeline lands
	static bool FailedPipelineKeepsLaterDraws()
	{
		FWebGpuErrorCounter Errors;
		FTextureRHIRef Target = CreateTexelTarget();
		FVertexShaderRHIRef VS = CreateFullScreenShader();
		FPixelShaderRHIRef Uint = CreateTexelShader(UintWgsl, {});
		FGraphicsPipelineStateRHIRef Failed = CreateTexelPipeline(VS, Uint);
		if (!Failed)
		{
			return false;
		}

		CmdList().BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Clear_Store), TEXT("WebRHITestsFailedPipeline"));
		SetTexelPipeline(CmdList(), Failed);
		CmdList().DrawPrimitive(0, 1, 1);
		CmdList().EndRenderPass();
		const int32 NumErrors = Errors.GetNumWhenIdle();

		FPixelShaderRHIRef White = CreateTexelShader(WhiteWgsl, {});
		DrawTexels(Target, VS, White, {}, 1);
		return NumErrors >= 1 && ReadTexel(Target) == FColor::White;
	}

	static bool RunAll()
	{
		struct FTest
		{
			const TCHAR* Name;
			bool (*Run)();
		};
		const FTest Tests[] =
		{
			{ TEXT("BufferUploadAndReadBack"), &BufferUploadAndReadBack },
			{ TEXT("CopyBufferRegion"), &CopyBufferRegion },
			{ TEXT("CopyBufferRegionUnaligned"), &CopyBufferRegionUnaligned },
			{ TEXT("ClearTypedBufferOffsetView"), &ClearTypedBufferOffsetView },
			{ TEXT("ClearStructuredBuffer"), &ClearStructuredBuffer },
			{ TEXT("UpdateAndCopyTexture"), &UpdateAndCopyTexture },
			{ TEXT("ClearTextureUAVs"), &ClearTextureUAVs },
			{ TEXT("StagingBufferWithFence"), &StagingBufferWithFence },
			{ TEXT("GatherHeaps"), &GatherHeaps },
			{ TEXT("FenceRewrittenBeforeRecording"), &FenceRewrittenBeforeRecording },
			{ TEXT("FenceWaitBeforeSubmit"), &FenceWaitBeforeSubmit },
			{ TEXT("QueryReusedBeforeRecording"), &QueryReusedBeforeRecording },
			{ TEXT("BindingsSurviveSubmit"), &BindingsSurviveSubmit },
			{ TEXT("ReleasedUnreadView"), &ReleasedUnreadView },
			{ TEXT("Texture2DViewOfArray"), &Texture2DViewOfArray },
			{ TEXT("UploadBeforePassLoad"), &UploadBeforePassLoad },
			{ TEXT("StagingBufferUnalignedOffset"), &StagingBufferUnalignedOffset },
			{ TEXT("UncompressedBlocksIntoBC"), &UncompressedBlocksIntoBC },
			{ TEXT("AsyncCreatedTextureMips"), &AsyncCreatedTextureMips },
			{ TEXT("MultisampledReadback"), &MultisampledReadback },
			{ TEXT("AlphaToCoverageSingleSample"), &AlphaToCoverageSingleSample },
			{ TEXT("BlendIntoIntegerTarget"), &BlendIntoIntegerTarget },
			{ TEXT("DepthSubRectangleReadback"), &DepthSubRectangleReadback },
			{ TEXT("PartialDepthCopySkipped"), &PartialDepthCopySkipped },
			{ TEXT("DepthUploadSkipped"), &DepthUploadSkipped },
			{ TEXT("UndecodableSurfaceReadEmpty"), &UndecodableSurfaceReadEmpty },
			{ TEXT("SrgbViewsOfStorageTexture"), &SrgbViewsOfStorageTexture },
			{ TEXT("SingleChannelUnormReadback"), &SingleChannelUnormReadback },
			{ TEXT("FailedPipelineKeepsLaterDraws"), &FailedPipelineKeepsLaterDraws },
			{ TEXT("UnreadableDepthReadEmpty"), &UnreadableDepthReadEmpty },
			{ TEXT("MipCopyFromOddOrigin"), &MipCopyFromOddOrigin },
		};
		int32 NumPassed = 0;
		for (const FTest& Test : Tests)
		{
			const bool bPassed = Test.Run();
			NumPassed += bPassed ? 1 : 0;
			UE_LOGF(LogWebRHITests, Display, "%ls %ls", bPassed ? TEXT("passed") : TEXT("FAILED"), Test.Name);
		}
		const int32 NumTests = UE_ARRAY_COUNT(Tests);
		UE_LOGF(LogWebRHITests, Display, "WEBRHITESTS %ls: %d of %d passed on %ls", NumPassed == NumTests ? TEXT("PASS") : TEXT("FAIL"), NumPassed, NumTests, *GRHIAdapterName);
		return NumPassed == NumTests;
	}
}

#if PLATFORM_WINDOWS

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	if (int32 Ret = GEngineLoop.PreInit(ArgC, ArgV))
	{
		return Ret;
	}
	UE::WebRHI::CreateStandaloneRHI();
	const bool bPassed = WebRHITests::RunAll();
	UE::WebRHI::DestroyStandaloneRHI();
	return bPassed ? 0 : 1;
}

#elif PLATFORM_WASM

static FString GCommandLine;

static void OnBrowserDeviceReady()
{
	FTaskTagScope::SetTagNone();
	FTaskTagScope Scope(ETaskTag::EGameThread);
	if (GEngineLoop.PreInit(*GCommandLine) != 0)
	{
		UE_LOGF(LogWebRHITests, Error, "WEBRHITESTS FAIL: PreInit");
		return;
	}
	UE::WebRHI::CreateStandaloneRHI();
	WebRHITests::RunAll();
}

int main(int ArgC, char* ArgV[])
{
	GCommandLine = FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr);
	UE::WebRHI::BeginCreateBrowserDevice(&OnBrowserDeviceReady);
	emscripten_exit_with_live_runtime();
}

#endif
