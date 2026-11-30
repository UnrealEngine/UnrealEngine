// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintGpuShaders.h"
#include "MeshPaintGpuUtils.h"
#include "Misc/AutomationTest.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "ShaderParameterStruct.h"
#include "ShaderPermutation.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	static TAutoConsoleVariable<bool> CVarAtomicMaxTestTiming(
		TEXT("MeshPaint.Test.AtomicMax.Timing"),
		false,
		TEXT("The AtomicMax test also times the atomic max on 16 M elements, on a buffer and on a texture, with several threads per element."));

	/** Must match the modes of MeshPaintAtomicMaxTest.usf. */
	enum class EMeshPaintAtomicMaxTestMode : int32
	{
		BufferMax,
		BufferCopy,
		TextureMax,
		TextureCopy,
		BufferStore,
		Num,
	};

	/**
	 * Raises the elements of a buffer or of a texture with an atomic max from many threads per element, or copies them to a
	 * texture the test can read back. It checks, and times, what a position source made of surface samples would rely on.
	 */
	class FMeshPaintAtomicMaxTestCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FMeshPaintAtomicMaxTestCS);
		SHADER_USE_PARAMETER_STRUCT(FMeshPaintAtomicMaxTestCS, FGlobalShader);

		class FModeDim : SHADER_PERMUTATION_INT("MESHPAINT_ATOMIC_MAX_MODE", (int32)EMeshPaintAtomicMaxTestMode::Num);
		using FPermutationDomain = TShaderPermutationDomain<FModeDim>;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(uint32, NumSlots)
			SHADER_PARAMETER(uint32, SlotsPerRow)
			SHADER_PARAMETER(uint32, RowSize)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSlots)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWSlotsTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Slots)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, SlotsTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutTexture)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(FGlobalShaderPermutationParameters const& InParameters)
		{
			return ShouldCompilePaintShader(InParameters.Platform);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FMeshPaintAtomicMaxTestCS, "/Plugin/MeshPainting/Private/MeshPaintAtomicMaxTest.usf", "MainCS", SF_Compute);

	/** The value a thread proposes for its slot. Must match the shader. */
	static uint32 GetAtomicMaxThreadValue(const uint32 InThreadIndex)
	{
		return InThreadIndex * 2654435761u;
	}

	static TShaderMapRef<FMeshPaintAtomicMaxTestCS> GetAtomicMaxShader(const EMeshPaintAtomicMaxTestMode InMode)
	{
		FMeshPaintAtomicMaxTestCS::FPermutationDomain Permutation;
		Permutation.Set<FMeshPaintAtomicMaxTestCS::FModeDim>((int32)InMode);
		return TShaderMapRef<FMeshPaintAtomicMaxTestCS>(GetGlobalShaderMap(GMaxRHIShaderPlatform), Permutation);
	}

	/**
	 * Adds the clear of the slots and the pass that raises them, with InThreads threads along each side of the dispatch. The slots are a buffer or a texture of InSlotsPerRow squared elements, by the mode.
	 */
	static void AddAtomicMaxPasses(FRDGBuilder& InOutGraphBuilder, const EMeshPaintAtomicMaxTestMode InMode, const int32 InSlotsPerRow, const FIntPoint InThreads, FRDGBufferRef& OutSlots, FRDGTextureRef& OutSlotsTexture)
	{
		const int32 NumSlots = InSlotsPerRow * InSlotsPerRow;
		const bool bTexture = InMode == EMeshPaintAtomicMaxTestMode::TextureMax;
		FMeshPaintAtomicMaxTestCS::FParameters* PassParameters = InOutGraphBuilder.AllocParameters<FMeshPaintAtomicMaxTestCS::FParameters>();
		PassParameters->NumSlots = (uint32)NumSlots;
		PassParameters->SlotsPerRow = (uint32)InSlotsPerRow;
		PassParameters->RowSize = (uint32)InThreads.X;
		if (bTexture)
		{
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(InSlotsPerRow, InSlotsPerRow), PF_R32_UINT, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
			OutSlotsTexture = InOutGraphBuilder.CreateTexture(Desc, TEXT("MeshPaint.AtomicMaxTest.SlotsTexture"));
			AddClearUAVPass(InOutGraphBuilder, InOutGraphBuilder.CreateUAV(OutSlotsTexture), FUintVector4(0, 0, 0, 0));
			PassParameters->RWSlotsTexture = InOutGraphBuilder.CreateUAV(OutSlotsTexture);
		}
		else
		{
			OutSlots = InOutGraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSlots), TEXT("MeshPaint.AtomicMaxTest.Slots"));
			AddClearUAVPass(InOutGraphBuilder, InOutGraphBuilder.CreateUAV(OutSlots, PF_R32_UINT), 0u);
			PassParameters->RWSlots = InOutGraphBuilder.CreateUAV(OutSlots, PF_R32_UINT);
		}
		// Never culled: the timing runs read nothing back, and the graph would drop a pass nobody reads.
		FComputeShaderUtils::AddPass(InOutGraphBuilder, RDG_EVENT_NAME("MeshPaintAtomicMaxTest"), ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, GetAtomicMaxShader(InMode), PassParameters, FComputeShaderUtils::GetGroupCount(InThreads, 8));
	}

	/** Runs InRowSize squared threads over InSlotsPerRow squared slots, and returns the slots as the GPU left them. */
	static TArray<uint32> RunAtomicMaxShader(const EMeshPaintAtomicMaxTestMode InMode, const int32 InSlotsPerRow, const int32 InRowSize)
	{
		TRefCountPtr<IPooledRenderTarget> Output;
		ENQUEUE_RENDER_COMMAND(MeshPaintAtomicMaxTest)([&Output, InMode, InSlotsPerRow, InRowSize](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGBufferRef Slots = nullptr;
			FRDGTextureRef SlotsTexture = nullptr;
			AddAtomicMaxPasses(GraphBuilder, InMode, InSlotsPerRow, FIntPoint(InRowSize, InRowSize), Slots, SlotsTexture);

			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(InSlotsPerRow, InSlotsPerRow), PF_A16B16G16R16, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
			const FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("MeshPaint.AtomicMaxTest.Copy"));
			FMeshPaintAtomicMaxTestCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMeshPaintAtomicMaxTestCS::FParameters>();
			PassParameters->NumSlots = (uint32)(InSlotsPerRow * InSlotsPerRow);
			PassParameters->SlotsPerRow = (uint32)InSlotsPerRow;
			PassParameters->OutTexture = GraphBuilder.CreateUAV(Texture);
			EMeshPaintAtomicMaxTestMode CopyMode = EMeshPaintAtomicMaxTestMode::BufferCopy;
			if (SlotsTexture != nullptr)
			{
				PassParameters->SlotsTexture = SlotsTexture;
				CopyMode = EMeshPaintAtomicMaxTestMode::TextureCopy;
			}
			else
			{
				PassParameters->Slots = GraphBuilder.CreateSRV(Slots, PF_R32_UINT);
			}
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MeshPaintAtomicMaxTestCopy"), GetAtomicMaxShader(CopyMode), PassParameters, FComputeShaderUtils::GetGroupCount(FIntPoint(InSlotsPerRow, InSlotsPerRow), 8));

			GraphBuilder.QueueTextureExtraction(Texture, &Output);
			GraphBuilder.Execute();
		});
		FlushRenderingCommands();

		TArray<uint32> Values;
		const TArray<FLinearColor> Texels = ReadTexture(Output->GetRHI());
		Values.Reserve(Texels.Num());
		for (FLinearColor const& Texel : Texels)
		{
			Values.Add((uint32)FMath::RoundToInt32(Texel.R * 65535.0f) | ((uint32)FMath::RoundToInt32(Texel.G * 65535.0f) << 16));
		}
		return Values;
	}

	/**
	 * Seconds the GPU takes to clear InSlotsPerRow squared slots and raise them from InThreads.X times InThreads.Y threads,
	 * from an idle GPU to an idle GPU. With one group of threads it is close to the clear alone.
	 */
	static double TimeAtomicMaxShader(const EMeshPaintAtomicMaxTestMode InMode, const int32 InSlotsPerRow, const FIntPoint InThreads)
	{
		double Seconds = 0.0;
		ENQUEUE_RENDER_COMMAND(MeshPaintAtomicMaxTiming)([&Seconds, InMode, InSlotsPerRow, InThreads](FRHICommandListImmediate& RHICmdList)
		{
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			const double StartSeconds = FPlatformTime::Seconds();
			{
				FRDGBuilder GraphBuilder(RHICmdList);
				FRDGBufferRef Slots = nullptr;
				FRDGTextureRef SlotsTexture = nullptr;
				AddAtomicMaxPasses(GraphBuilder, InMode, InSlotsPerRow, InThreads, Slots, SlotsTexture);
				GraphBuilder.Execute();
			}
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			Seconds = FPlatformTime::Seconds() - StartSeconds;
		});
		FlushRenderingCommands();
		return Seconds;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintAtomicMaxTest, "Editor.MeshPainting.Gpu.AtomicMax", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintAtomicMaxTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	const FString Platform = FString::Printf(TEXT("RHI %s, shader platform %s"), GDynamicRHI->GetName(), *FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform).ToString());

	// 4 M threads on 65,536 slots, 64 threads per slot.
	constexpr int32 SlotsPerRow = 256;
	constexpr int32 RowSize = 2048;
	const int32 NumSlots = SlotsPerRow * SlotsPerRow;
	TArray<uint32> Expected;
	Expected.Init(0, NumSlots);
	int32 NumAboveHalf = 0;
	for (uint32 ThreadIndex = 0; ThreadIndex < (uint32)(RowSize * RowSize); ++ThreadIndex)
	{
		uint32& Slot = Expected[ThreadIndex % (uint32)NumSlots];
		Slot = FMath::Max(Slot, GetAtomicMaxThreadValue(ThreadIndex));
	}
	for (const uint32 Value : Expected)
	{
		NumAboveHalf += (Value >= 0x80000000u) ? 1 : 0;
	}
	TestTrue(TEXT("The values use the top bit, so the comparison is unsigned"), NumAboveHalf > 0);

	const TPair<EMeshPaintAtomicMaxTestMode, const TCHAR*> Kinds[] = { { EMeshPaintAtomicMaxTestMode::BufferMax, TEXT("buffer") }, { EMeshPaintAtomicMaxTestMode::TextureMax, TEXT("texture") } };
	for (TPair<EMeshPaintAtomicMaxTestMode, const TCHAR*> const& Kind : Kinds)
	{
		const TArray<uint32> GpuValues = RunAtomicMaxShader(Kind.Key, SlotsPerRow, RowSize);
		if (!TestEqual(*FString::Printf(TEXT("Every slot of the %s was read back"), Kind.Value), GpuValues.Num(), NumSlots))
		{
			continue;
		}
		int32 NumMismatches = 0;
		for (int32 Slot = 0; Slot < NumSlots; ++Slot)
		{
			NumMismatches += (GpuValues[Slot] != Expected[Slot]) ? 1 : 0;
		}
		TestEqual(*FString::Printf(TEXT("Every slot of the %s holds the largest value its threads proposed"), Kind.Value), NumMismatches, 0);
		AddInfo(FString::Printf(TEXT("Atomic max on a %s: %d of %d slots differ, %s."), Kind.Value, NumMismatches, NumSlots, *Platform));
	}

	if (CVarAtomicMaxTestTiming.GetValueOnGameThread())
	{
		// The elements of a 4096 texture. A thread per element is a mesh with one surface per texel, 8 and 64 are deep stacks.
		constexpr int32 TimedSlotsPerRow = 4096;
		const TPair<int32, FIntPoint> ThreadCounts[] = { { 1, FIntPoint(1, 1) }, { 2, FIntPoint(2, 1) }, { 8, FIntPoint(4, 2) }, { 64, FIntPoint(8, 8) } };
		const TPair<EMeshPaintAtomicMaxTestMode, const TCHAR*> TimedKinds[] = {
			{ EMeshPaintAtomicMaxTestMode::BufferStore, TEXT("plain store on a buffer") },
			{ EMeshPaintAtomicMaxTestMode::BufferMax, TEXT("atomic max on a buffer") },
			{ EMeshPaintAtomicMaxTestMode::TextureMax, TEXT("atomic max on a texture") } };
		for (TPair<EMeshPaintAtomicMaxTestMode, const TCHAR*> const& Kind : TimedKinds)
		{
			// The first run of a shader pays for its pipeline.
			TimeAtomicMaxShader(Kind.Key, TimedSlotsPerRow, FIntPoint(TimedSlotsPerRow, TimedSlotsPerRow));
			const double ClearSeconds = FMath::Min(TimeAtomicMaxShader(Kind.Key, TimedSlotsPerRow, FIntPoint(8, 8)), TimeAtomicMaxShader(Kind.Key, TimedSlotsPerRow, FIntPoint(8, 8)));
			for (TPair<int32, FIntPoint> const& ThreadCount : ThreadCounts)
			{
				const FIntPoint Threads(TimedSlotsPerRow * ThreadCount.Value.X, TimedSlotsPerRow * ThreadCount.Value.Y);
				const double Seconds = FMath::Min(TimeAtomicMaxShader(Kind.Key, TimedSlotsPerRow, Threads), TimeAtomicMaxShader(Kind.Key, TimedSlotsPerRow, Threads));
				AddInfo(FString::Printf(TEXT("Timing, %s, 16 M elements, %d threads per element: %.2f ms with the clear, %.2f ms without, %s."),
					Kind.Value, ThreadCount.Key, Seconds * 1000.0, (Seconds - ClearSeconds) * 1000.0, *Platform));
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
