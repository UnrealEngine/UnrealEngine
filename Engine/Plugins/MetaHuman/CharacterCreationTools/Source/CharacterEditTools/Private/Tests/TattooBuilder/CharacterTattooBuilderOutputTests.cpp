// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include <atomic>

#include "Algo/Sort.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "DynamicRHI.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RHIGlobals.h"
#include "RHIStats.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

/**
 * GenerateOutputs at 4K (the Assembly size) on the GPU and the CPU backend, plus the "4K output (Face + Body)" row of the
 * CPU/GPU backend decision table. Two paths are measured:
 * - "tool": UCharacterEditTattooBuilderTool::GenerateOutputs(4096), what Assembly calls;
 * - "request": the same request GenerateOutputs builds (4 new RGBA16F 4K targets, Face native + Body through a synthetic
 *   16-island transfer, gutter Config::GetGutterPixels(4096) = 16), submitted straight to the compositor (the
 *   compositor cost without the tool's state handling).
 * Both tests need the GPU (NonNullRHI): -nullrhi runs skip them; a GPU leg that silently ran on the CPU backend is an error.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::OutputTests
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	const FName TestBodyId = TEXT("TestBody");
	constexpr int32 OutputResolution = 4096;
	constexpr int32 ArtworkSize = 512;
	constexpr int32 NumArtworks = 8;
	/** GPU/CPU parity tolerance: mean <= 1/255 per channel, max <= 4/255 on >= 99.9 % of the pixels. */
	constexpr double MeanTolerance = 1.0 / 255.0;
	constexpr float MaxTolerance = 4.0f / 255.0f;
	constexpr double WithinFraction = 0.999;
	/** Target "4K output (Face + Body) <= 2 s GPU": <= 2 s cold, <= 1 s warm for 50 layers (logged, not asserted). */
	constexpr double ColdTargetMs = 2000.0;
	constexpr double WarmTargetMs = 1000.0;
	/** Backend decision rule: the GPU wins when its warm time is at least this factor faster than the CPU's. */
	constexpr double GpuWinFactor = 1.5;

	/** The compositor factory's log line when it falls back from the GPU backend (CharacterTattooBuilderCompositorFactory.cpp). */
	const TCHAR* const CpuFallbackLog = TEXT("the GPU compositor is not available on this RHI; using the CPU compositor");

	/** Counts log lines containing InNeedle while alive (any thread). */
	class FScopedLogCounter final : public FOutputDevice
	{
	public:
		explicit FScopedLogCounter(const TCHAR* InNeedle)
			: Needle(InNeedle)
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedLogCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* InMessage, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			if (InMessage && FCString::Strifind(InMessage, *Needle))
			{
				Count.fetch_add(1);
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		int32 Get() const
		{
			return Count.load();
		}

	private:
		FString Needle;
		std::atomic<int32> Count{ 0 };
	};

	/**
	 * High-water mark of the render-target pool over a scope. RDG pooled textures (every transient texture of a graph on an
	 * RHI without the transient allocator) go back to GRenderTargetPool unused when the graph ends, and the pool only frees
	 * unused elements on TickPoolElements/FreeUnusedResources, which no frame runs inside a synchronous test call. So with the
	 * unused elements freed at Begin, the pool size at End is the peak of pooled memory the scope needed (its live targets plus
	 * everything RDG allocated at the same time), not an after-run sample of what is still referenced.
	 */
	struct FPoolHighWater
	{
		uint32 BaselineKB = 0;
		uint32 PeakKB = 0;

		void Begin()
		{
			FlushRenderingCommands();
			ENQUEUE_RENDER_COMMAND(TattooOutputPoolTrim)([this](FRHICommandListImmediate&)
			{
				GRenderTargetPool.FreeUnusedResources();
				uint32 Count = 0;
				uint32 UsedKB = 0;
				GRenderTargetPool.GetStats(Count, BaselineKB, UsedKB);
			});
			FlushRenderingCommands();
		}

		/** Peak pool growth since Begin (KB). */
		uint32 End()
		{
			FlushRenderingCommands();
			uint32 WholeKB = 0;
			ENQUEUE_RENDER_COMMAND(TattooOutputPoolPeak)([&WholeKB](FRHICommandListImmediate&)
			{
				uint32 Count = 0;
				uint32 UsedKB = 0;
				GRenderTargetPool.GetStats(Count, WholeKB, UsedKB);
			});
			FlushRenderingCommands();
			PeakKB = WholeKB > BaselineKB ? WholeKB - BaselineKB : 0;
			return PeakKB;
		}
	};

	/**
	 * RDG/RT-pool high-water mark (KB) of InRun. RHIs with a transient allocator (Vulkan, D3D12) place RDG graph textures in
	 * transient heaps the pool doesn't see, so the measurement runs with r.RDG.TransientAllocator 0: every graph texture then comes
	 * from GRenderTargetPool and FPoolHighWater sees the peak (an upper bound of the aliased transient peak). Buffers (pooled by
	 * RDG separately) are not included. A separate call from the timed ones, so the timings keep the default allocator.
	 */
	uint32 MeasurePoolPeakKB(TFunctionRef<void()> InRun)
	{
		IConsoleVariable* TransientAllocator = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.TransientAllocator"));
		const int32 Previous = TransientAllocator ? TransientAllocator->GetInt() : 0;
		if (TransientAllocator)
		{
			TransientAllocator->Set(0, ECVF_SetByCode);
		}
		FPoolHighWater HighWater;
		HighWater.Begin();
		InRun();
		const uint32 PeakKB = HighWater.End();
		if (TransientAllocator)
		{
			TransientAllocator->Set(Previous, ECVF_SetByCode);
			FlushRenderingCommands();
		}
		return PeakKB;
	}

	/** The GPU legs must run on the GPU: the RHI has the compositor. */
	bool CheckGpuBackendPossible(FAutomationTestBase& InTest)
	{
		if (!InTest.TestTrue(TEXT("The GPU compositor is available on this RHI (the test is NonNullRHI; a GPU leg on the CPU backend is not a measurement)"),
			FCharacterTattooBuilderGPUCompositor::IsAvailable()))
		{
			return false;
		}
		return true;
	}

	inline double ToMiB(int64 InBytes)
	{
		return static_cast<double>(InBytes) / (1024.0 * 1024.0);
	}

	inline double DeltaMiB(uint64 InAfter, uint64 InBefore)
	{
		return ToMiB(static_cast<int64>(InAfter) - static_cast<int64>(InBefore));
	}

	/** Live UTextureRenderTarget2D objects ("obj list class=TextureRenderTarget2D", CDO excluded). */
	int32 CountRenderTargets()
	{
		int32 Count = 0;
		for (TObjectIterator<UTextureRenderTarget2D> It; It; ++It)
		{
			if (!It->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && IsValid(*It))
			{
				++Count;
			}
		}
		return Count;
	}

	/** Seeded artwork (registered with an in-memory reader for the CPU compositor; the textures also carry Source for the tool's CPU backend). */
	struct FArtworkSet
	{
		TSharedRef<FCharacterTattooBuilderInMemoryArtworkReader> Reader = MakeShared<FCharacterTattooBuilderInMemoryArtworkReader>();
		TArray<TStrongObjectPtr<UTexture2D>> Textures;

		FArtworkSet()
		{
			for (int32 Index = 0; Index < NumArtworks; ++Index)
			{
				const TArray<FColor> Pixels = MakePatternPixels(4000 + Index, ArtworkSize);
				UTexture2D* Texture = MakeTexture(Pixels, ArtworkSize);
				Reader->Add(Texture, MakeImage(Pixels, ArtworkSize));
				Textures.Emplace(Texture);
			}
			FlushRenderingCommands();
		}
	};

	/** InCount seeded UV layers on InSurface, with centres kept away from the atlas borders. */
	TArray<FCharacterTattooBuilderLayer> MakeLayers(const FArtworkSet& InArtwork, FName InSurface, int32 InCount, int32 InSeed)
	{
		FRandomStream Random(InSeed);
		TArray<FCharacterTattooBuilderLayer> Layers;
		for (int32 Index = 0; Index < InCount; ++Index)
		{
			Layers.Add(UE::CharacterEditTools::Tattoo::Tests::MakeLayer(InSurface, FVector2D(Random.FRandRange(0.15f, 0.85f), Random.FRandRange(0.15f, 0.8f)),
				FVector2D(Random.FRandRange(0.08f, 0.3f), Random.FRandRange(0.08f, 0.3f)), Random.FRandRange(-180.0f, 180.0f),
				InArtwork.Textures[Random.RandRange(0, InArtwork.Textures.Num() - 1)].Get(), Random.FRandRange(0.3f, 1.0f), true,
				FString::Printf(TEXT("%s %d"), *InSurface.ToString(), Index)));
		}
		return Layers;
	}

	FCharacterTattooBuilderState MakeState(const FArtworkSet& InArtwork, int32 InFaceLayers, int32 InBodyLayers, int32 InSeed)
	{
		FCharacterTattooBuilderState State;
		State.Layers = MakeLayers(InArtwork, UE::CharacterEditTools::Tattoo::Tests::FaceSurface, InFaceLayers, InSeed);
		State.Layers.Append(MakeLayers(InArtwork, UE::CharacterEditTools::Tattoo::Tests::BodySurface, InBodyLayers, InSeed + 1));
		return State;
	}

	/** MakeTestConfig with synthetic body transfer data, small realtime maps and no auto update (only GenerateOutputs renders). */
	TStrongObjectPtr<UCharacterTattooBuilderConfig> MakeConfig(UCharacterTattooBuilderSurfaceData* InBodyData)
	{
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(UE::CharacterEditTools::Tattoo::Tests::MakeTestConfig());
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
		}
		Config->Quality.bAutoUpdate = false;
		Config->Limits.MaxLayers = 128;
		for (FCharacterTattooBuilderSurfaceConfig& Surface : Config->Surfaces)
		{
			if (Surface.Name == UE::CharacterEditTools::Tattoo::Tests::BodySurface)
			{
				Surface.SurfaceData.Add(TestBodyId, InBodyData);
			}
		}
		return Config;
	}

	/**
	 * A tool on InBackend. The backend switch must succeed and, for "GPU", the factory must not fall back to the CPU compositor
	 * (its fallback is only logged); either failure is a test error and returns false.
	 */
	bool MakeTool(FAutomationTestBase& InTest, UCharacterTattooBuilderConfig* InConfig, const FCharacterTattooBuilderState& InState, ECharacterTattooBuilderBackend InBackend,
		TStrongObjectPtr<UCharacterEditTattooBuilderTool>& OutTool)
	{
		OutTool.Reset(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = InConfig;
		Params.InitialState = InState;
		Params.BodyId = TestBodyId;
		Params.ToolName = TEXT("TattooBuilderOutput");
		OutTool->Initialize(Params);
		FText Error;
		bool bBackendSet = false;
		int32 Fallbacks = 0;
		{
			FScopedLogCounter CpuFallback(CpuFallbackLog);
			bBackendSet = OutTool->SetCompositorBackend(InBackend, Error);
			Fallbacks = CpuFallback.Get();
		}
		OutTool->WaitForIdle(60.f);
		if (!InTest.TestTrue(FString::Printf(TEXT("SetCompositorBackend(%s) (%s)"), *UEnum::GetValueAsString(InBackend), *Error.ToString()), bBackendSet))
		{
			return false;
		}
		if (InBackend == ECharacterTattooBuilderBackend::GPU && Fallbacks > 0)
		{
			InTest.AddError(TEXT("The tool's GPU backend fell back to the CPU compositor (the factory logged it); the GPU leg would measure the CPU."));
			return false;
		}
		return true;
	}

	bool ReadF16(UTextureRenderTarget2D* InTarget, TArray<FFloat16Color>& OutPixels)
	{
		FTextureRenderTargetResource* Resource = InTarget ? InTarget->GameThread_GetRenderTargetResource() : nullptr;
		OutPixels.Reset();
		return Resource && UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputFloat16(Resource, OutPixels) && OutPixels.Num() == InTarget->SizeX * InTarget->SizeY;
	}

	struct FF16Diff
	{
		double MeanAbs[4] = { 0.0, 0.0, 0.0, 0.0 };
		double MaxAbs = 0.0;
		double FractionWithinMax = 0.0;
		int64 NumPixels = 0;
		int64 CoveredA = 0;
		int64 CoveredB = 0;

		bool Passes() const
		{
			return NumPixels > 0 && FMath::Max(FMath::Max(MeanAbs[0], MeanAbs[1]), FMath::Max(MeanAbs[2], MeanAbs[3])) <= MeanTolerance
				&& FractionWithinMax >= WithinFraction;
		}

		FString ToString() const
		{
			return FString::Printf(TEXT("mean (%.5f, %.5f, %.5f, %.5f), max %.4f, within 4/255 %.5f %%, covered %lld / %lld of %lld"),
				MeanAbs[0], MeanAbs[1], MeanAbs[2], MeanAbs[3], MaxAbs, 100.0 * FractionWithinMax, CoveredA, CoveredB, NumPixels);
		}
	};

	FF16Diff CompareF16(const TArray<FFloat16Color>& InA, const TArray<FFloat16Color>& InB)
	{
		FF16Diff Diff;
		const int64 Num = FMath::Min(InA.Num(), InB.Num());
		if (Num == 0 || InA.Num() != InB.Num())
		{
			return Diff;
		}
		Diff.NumPixels = Num;
		int64 Within = 0;
		for (int64 Index = 0; Index < Num; ++Index)
		{
			const FFloat16Color& A = InA[Index];
			const FFloat16Color& B = InB[Index];
			const float D[4] = { FMath::Abs(A.R.GetFloat() - B.R.GetFloat()), FMath::Abs(A.G.GetFloat() - B.G.GetFloat()),
				FMath::Abs(A.B.GetFloat() - B.B.GetFloat()), FMath::Abs(A.A.GetFloat() - B.A.GetFloat()) };
			float PixelMax = 0.0f;
			for (int32 Channel = 0; Channel < 4; ++Channel)
			{
				Diff.MeanAbs[Channel] += D[Channel];
				PixelMax = FMath::Max(PixelMax, D[Channel]);
			}
			Diff.MaxAbs = FMath::Max(Diff.MaxAbs, static_cast<double>(PixelMax));
			Within += PixelMax <= MaxTolerance ? 1 : 0;
			Diff.CoveredA += A.A.GetFloat() > 0.0f ? 1 : 0;
			Diff.CoveredB += B.A.GetFloat() > 0.0f ? 1 : 0;
		}
		for (double& Mean : Diff.MeanAbs)
		{
			Mean /= Num;
		}
		Diff.FractionWithinMax = static_cast<double>(Within) / Num;
		return Diff;
	}

	/** Colour + alpha readbacks of one surface. */
	struct FSurfacePixels
	{
		TArray<FFloat16Color> Color;
		TArray<FFloat16Color> Alpha;
	};

	bool ReadOutput(const FCharacterTattooBuilderSurfaceOutput& InOutput, FSurfacePixels& OutPixels)
	{
		return ReadF16(InOutput.Color, OutPixels.Color) && ReadF16(InOutput.Alpha, OutPixels.Alpha);
	}

	const FCharacterTattooBuilderSurfaceOutput* FindOutput(const TArray<FCharacterTattooBuilderSurfaceOutput>& InOutputs, FName InSurface)
	{
		return InOutputs.FindByPredicate([InSurface](const FCharacterTattooBuilderSurfaceOutput& InEntry) { return InEntry.Surface == InSurface; });
	}

	/** The composite layers BuildRequest makes from the UV layers of InSurface. */
	TArray<FCharacterTattooBuilderCompositeLayer> ToCompositeLayers(const FCharacterTattooBuilderState& InState, FName InSurface)
	{
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		for (const FCharacterTattooBuilderLayer& Layer : InState.Layers)
		{
			if (Layer.Kind == ECharacterTattooBuilderLayerKind::UV && Layer.UV.Surface == InSurface && Layer.Contributes())
			{
				FCharacterTattooBuilderCompositeLayer& Composite = Layers.AddDefaulted_GetRef();
				Composite.Id = Layer.Id;
				Composite.Artwork = Layer.Artwork;
				Composite.Center = FVector2f(Layer.UV.Center);
				Composite.Size = FVector2f(Layer.UV.Size);
				Composite.AngleRadians = FMath::DegreesToRadians(Layer.UV.RotationDegrees);
				Composite.Opacity = Layer.Opacity;
			}
		}
		return Layers;
	}

	/** The request GenerateOutputs builds: 4 new 4K targets, Face native, Body through the transfer. */
	struct FDirectRequest
	{
		TUniquePtr<FTargets> Face;
		TUniquePtr<FTargets> Body;

		bool Run(ICharacterTattooBuilderCompositor& InCompositor, const FCharacterTattooBuilderState& InState,
			const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>& InTransfer, int32 InGutter, int64 InRevision, FCharacterTattooBuilderCompositeStats* OutStats)
		{
			Face = MakeUnique<FTargets>(OutputResolution);
			Body = MakeUnique<FTargets>(OutputResolution);
			FCharacterTattooBuilderCompositeRequest Request;
			Request.Revision = InRevision;
			Request.Surfaces.Add(MakeSurfaceRequest(UE::CharacterEditTools::Tattoo::Tests::FaceSurface, OutputResolution,
				ToCompositeLayers(InState, UE::CharacterEditTools::Tattoo::Tests::FaceSurface), *Face));
			Request.Surfaces.Add(MakeSurfaceRequest(UE::CharacterEditTools::Tattoo::Tests::BodySurface, OutputResolution,
				ToCompositeLayers(InState, UE::CharacterEditTools::Tattoo::Tests::BodySurface), *Body, InTransfer, InGutter));
			return SubmitAndWait(InCompositor, MoveTemp(Request), OutStats);
		}

		void Release()
		{
			Face.Reset();
			Body.Reset();
		}
	};

	struct FSeries
	{
		TArray<double> Values;

		void Add(double InValue)
		{
			if (InValue >= 0.0)
			{
				Values.Add(InValue);
			}
		}
		double Median() const
		{
			if (Values.IsEmpty())
			{
				return -1.0;
			}
			TArray<double> Sorted = Values;
			Algo::Sort(Sorted);
			const int32 Mid = Sorted.Num() / 2;
			return (Sorted.Num() % 2) ? Sorted[Mid] : 0.5 * (Sorted[Mid - 1] + Sorted[Mid]);
		}
		double P95() const
		{
			if (Values.IsEmpty())
			{
				return -1.0;
			}
			TArray<double> Sorted = Values;
			Algo::Sort(Sorted);
			return Sorted[FMath::Clamp(FMath::CeilToInt32(0.95 * Sorted.Num()) - 1, 0, Sorted.Num() - 1)];
		}
		double Min() const
		{
			return Values.IsEmpty() ? -1.0 : FMath::Min(Values);
		}
		double Max() const
		{
			return Values.IsEmpty() ? -1.0 : FMath::Max(Values);
		}
	};

	FString Fmt(double InValue)
	{
		return InValue < 0.0 ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.1f"), InValue);
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderOutputGenerate4KTest, "CharacterCreationTools.TattooBuilder.Output.Generate4K",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderOutputGenerate4KTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::OutputTests;

	if (!CheckGpuBackendPossible(*this))
	{
		return false;
	}
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> BodyData(UE::CharacterEditTools::Tattoo::Tests::MakeBodyLikeSurfaceData(TestBodyId));
	if (!TestNotNull(TEXT("Synthetic body-like surface data"), BodyData.Get()))
	{
		return false;
	}
	FText Error;
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = FCharacterTattooBuilderUVTransferBuffers::FindOrCreate(BodyData.Get(), &Error);
	if (!TestTrue(FString::Printf(TEXT("Synthetic body transfer buffers (%s)"), *Error.ToString()), Transfer.IsValid()))
	{
		return false;
	}

	const FArtworkSet Artwork;
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config = MakeConfig(BodyData.Get());
	const int32 Gutter = Config->GetGutterPixels(OutputResolution);
	TestEqual(TEXT("4K gutter is 16 px"), Gutter, 16);
	// 50 seeded layers split over Face and Body.
	const FCharacterTattooBuilderState State = MakeState(Artwork, 25, 25, 8100);
	TestEqual(TEXT("Synthetic body transfer matches the benchmark shape"), Transfer->GetNumTriangles(), 51200);
	AddInfo(FString::Printf(TEXT("4K: %d layers (25 Face + 25 Body), synthetic 16-island transfer %d triangles, gutter %d px."), State.Layers.Num(), Transfer->GetNumTriangles(), Gutter));

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	const int32 TargetsBefore = CountRenderTargets();
	const FMemorySample MemoryBefore = FMemorySample::Take();

	// ---- Tool path: GenerateOutputs(4096) on GPU (cold + warm) then CPU. ----
	TMap<FName, FSurfacePixels> ToolPixels[2];
	double ToolGpuColdMs = -1.0;
	double ToolGpuWarmMs = -1.0;
	uint32 ToolGpuPoolPeakKB = 0;
	FMemorySample MemoryToolGpu;
	const ECharacterTattooBuilderBackend Backends[2] = { ECharacterTattooBuilderBackend::GPU, ECharacterTattooBuilderBackend::CPU };
	for (int32 BackendIndex = 0; BackendIndex < 2; ++BackendIndex)
	{
		const ECharacterTattooBuilderBackend Backend = Backends[BackendIndex];
#if !WITH_EDITORONLY_DATA
		if (Backend == ECharacterTattooBuilderBackend::CPU)
		{
			AddInfo(TEXT("CPU tool backend skipped: its default artwork reader needs Texture->Source."));
			continue;
		}
#endif
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;
		ON_SCOPE_EXIT
		{
			if (Tool)
			{
				Tool->Shutdown();
			}
		};
		if (!MakeTool(*this, Config.Get(), State, Backend, Tool))
		{
			return false;
		}
		const int32 Runs = Backend == ECharacterTattooBuilderBackend::GPU ? 2 : 1;
		for (int32 Run = 0; Run < Runs; ++Run)
		{
			FScopedLogCounter MissingTransfer(TEXT("without transfer buffers"));
			TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
			const double Start = FPlatformTime::Seconds();
			const bool bGenerated = Tool->GenerateOutputs(OutputResolution, nullptr, Outputs, Error);
			const double Ms = 1000.0 * (FPlatformTime::Seconds() - Start);
			if (!TestTrue(FString::Printf(TEXT("%s GenerateOutputs(4096) run %d: %s"), *UEnum::GetValueAsString(Backend), Run, *Error.ToString()), bGenerated))
			{
				return false;
			}
			if (MissingTransfer.Get() > 0)
			{
				// BuildRequest sends the transfer buffers: a cleared Body is a regression.
				AddError(FString::Printf(TEXT("%s run %d: the tool's Body request carries no transfer buffers, so GenerateOutputs cleared the Body map (BuildRequest must set FCharacterTattooBuilderTransferGeometry::Buffers)."),
					*UEnum::GetValueAsString(Backend), Run));
			}
			AddInfo(FString::Printf(TEXT("tool %s GenerateOutputs(4096) %s: %.1f ms."), *UEnum::GetValueAsString(Backend), Run == 0 ? TEXT("cold") : TEXT("warm"), Ms));
			if (Backend == ECharacterTattooBuilderBackend::GPU)
			{
				(Run == 0 ? ToolGpuColdMs : ToolGpuWarmMs) = Ms;
				MemoryToolGpu = FMemorySample::Take();
			}
			if (Backend == ECharacterTattooBuilderBackend::GPU && Run + 1 == Runs)
			{
				// Peak of the pooled render memory of one warm GenerateOutputs (untimed call; see MeasurePoolPeakKB).
				ToolGpuPoolPeakKB = MeasurePoolPeakKB([&Tool, &Error]()
				{
					TArray<FCharacterTattooBuilderSurfaceOutput> Measured;
					Tool->GenerateOutputs(OutputResolution, nullptr, Measured, Error);
				});
			}
			if (Run + 1 == Runs)
			{
				AddInfo(FString::Printf(TEXT("%s: %d TextureRenderTarget2D objects alive with the outputs (%d before the tools)."), *UEnum::GetValueAsString(Backend), CountRenderTargets(), TargetsBefore));
				for (const FName Surface : { FaceSurface, BodySurface })
				{
					const FCharacterTattooBuilderSurfaceOutput* Output = FindOutput(Outputs, Surface);
					if (TestNotNull(FString::Printf(TEXT("%s %s output"), *UEnum::GetValueAsString(Backend), *Surface.ToString()), Output))
					{
						TestTrue(FString::Printf(TEXT("%s %s output is 4096^2"), *UEnum::GetValueAsString(Backend), *Surface.ToString()),
							Output->Color && Output->Color->SizeX == OutputResolution && Output->Alpha && Output->Alpha->SizeX == OutputResolution);
						TestTrue(FString::Printf(TEXT("%s %s readback"), *UEnum::GetValueAsString(Backend), *Surface.ToString()), ReadOutput(*Output, ToolPixels[BackendIndex].Add(Surface)));
					}
				}
			}
		}
	}
	for (const FName Surface : { FaceSurface, BodySurface })
	{
		const FSurfacePixels* Gpu = ToolPixels[0].Find(Surface);
		const FSurfacePixels* Cpu = ToolPixels[1].Find(Surface);
		if (!Gpu || !Cpu)
		{
			continue;
		}
		const FF16Diff Color = CompareF16(Gpu->Color, Cpu->Color);
		const FF16Diff Alpha = CompareF16(Gpu->Alpha, Cpu->Alpha);
		AddInfo(FString::Printf(TEXT("tool %s GPU vs CPU colour: %s"), *Surface.ToString(), *Color.ToString()));
		AddInfo(FString::Printf(TEXT("tool %s GPU vs CPU alpha: %s"), *Surface.ToString(), *Alpha.ToString()));
		TestTrue(FString::Printf(TEXT("tool %s colour: GPU and CPU agree within A6"), *Surface.ToString()), Color.Passes());
		TestTrue(FString::Printf(TEXT("tool %s alpha: GPU and CPU agree within A6"), *Surface.ToString()), Alpha.Passes());
		TestTrue(FString::Printf(TEXT("tool %s GPU map is not empty"), *Surface.ToString()), Color.CoveredA > 0);
	}
	ToolPixels[0].Reset();
	ToolPixels[1].Reset();

	// ---- Direct request: Face + Body with the synthetic transfer, GPU (cold + warm) vs CPU reference. ----
	FSurfacePixels DirectPixels[2][2];
	double DirectGpuColdMs = -1.0;
	double DirectGpuWarmMs = -1.0;
	uint32 DirectGpuPoolPeakKB = 0;
	FMemorySample MemoryDirectGpu;
	{
		FCharacterTattooBuilderGPUCompositor Gpu;
		FDirectRequest Direct;
		for (int32 Run = 0; Run < 2; ++Run)
		{
			FCharacterTattooBuilderCompositeStats Stats;
			const double Start = FPlatformTime::Seconds();
			if (!TestTrue(FString::Printf(TEXT("GPU direct 4K request run %d completes"), Run), Direct.Run(Gpu, State, Transfer, Gutter, 100 + Run, &Stats)))
			{
				return false;
			}
			const double Ms = 1000.0 * (FPlatformTime::Seconds() - Start);
			(Run == 0 ? DirectGpuColdMs : DirectGpuWarmMs) = Ms;
			MemoryDirectGpu = FMemorySample::Take();
			AddInfo(FString::Printf(TEXT("direct GPU Face+Body 4K %s: %.1f ms wall incl. 4 target allocations (compositor end to end %.1f ms)."),
				Run == 0 ? TEXT("cold") : TEXT("warm"), Ms, Stats.EndToEndMs));
		}
		TestTrue(TEXT("GPU direct Face readback"), ReadF16(Direct.Face->Color.Get(), DirectPixels[0][0].Color) && ReadF16(Direct.Face->Alpha.Get(), DirectPixels[0][0].Alpha));
		TestTrue(TEXT("GPU direct Body readback"), ReadF16(Direct.Body->Color.Get(), DirectPixels[0][1].Color) && ReadF16(Direct.Body->Alpha.Get(), DirectPixels[0][1].Alpha));
		Direct.Release();
		DirectGpuPoolPeakKB = MeasurePoolPeakKB([&]()
		{
			FDirectRequest Measured;
			Measured.Run(Gpu, State, Transfer, Gutter, 102, nullptr);
			Measured.Release();
		});
	}
	{
		FCharacterTattooBuilderCPUCompositor Cpu(Artwork.Reader);
		FDirectRequest Direct;
		const double Start = FPlatformTime::Seconds();
		if (!TestTrue(TEXT("CPU direct 4K request completes"), Direct.Run(Cpu, State, Transfer, Gutter, 200, nullptr)))
		{
			return false;
		}
		AddInfo(FString::Printf(TEXT("direct CPU Face+Body 4K: %.1f ms wall."), 1000.0 * (FPlatformTime::Seconds() - Start)));
		TestTrue(TEXT("CPU direct Face readback"), ReadF16(Direct.Face->Color.Get(), DirectPixels[1][0].Color) && ReadF16(Direct.Face->Alpha.Get(), DirectPixels[1][0].Alpha));
		TestTrue(TEXT("CPU direct Body readback"), ReadF16(Direct.Body->Color.Get(), DirectPixels[1][1].Color) && ReadF16(Direct.Body->Alpha.Get(), DirectPixels[1][1].Alpha));
		Direct.Release();
	}
	for (int32 SurfaceIndex = 0; SurfaceIndex < 2; ++SurfaceIndex)
	{
		const TCHAR* Name = SurfaceIndex == 0 ? TEXT("Face") : TEXT("Body");
		const FF16Diff Color = CompareF16(DirectPixels[0][SurfaceIndex].Color, DirectPixels[1][SurfaceIndex].Color);
		const FF16Diff Alpha = CompareF16(DirectPixels[0][SurfaceIndex].Alpha, DirectPixels[1][SurfaceIndex].Alpha);
		AddInfo(FString::Printf(TEXT("direct %s GPU vs CPU colour: %s"), Name, *Color.ToString()));
		AddInfo(FString::Printf(TEXT("direct %s GPU vs CPU alpha: %s"), Name, *Alpha.ToString()));
		TestTrue(FString::Printf(TEXT("direct %s colour: GPU and CPU agree within A6"), Name), Color.Passes());
		TestTrue(FString::Printf(TEXT("direct %s alpha: GPU and CPU agree within A6"), Name), Alpha.Passes());
		TestTrue(FString::Printf(TEXT("direct %s GPU map is not empty"), Name), Color.CoveredA > 0);
	}
	for (FSurfacePixels (&Row)[2] : DirectPixels)
	{
		for (FSurfacePixels& Pixels : Row)
		{
			Pixels = FSurfacePixels();
		}
	}

	// ---- Time and memory (logged; the time targets are not asserted). ----
	AddInfo(FString::Printf(TEXT("B8 GPU end to end, 50 layers (25 Face + 25 Body) at 4K, tool GenerateOutputs: cold %.1f ms (target %.0f), warm %.1f ms (target %.0f); direct request cold %.1f / warm %.1f ms."),
		ToolGpuColdMs, ColdTargetMs, ToolGpuWarmMs, WarmTargetMs, DirectGpuColdMs, DirectGpuWarmMs));
	if (ToolGpuColdMs > ColdTargetMs || ToolGpuWarmMs > WarmTargetMs)
	{
		AddWarning(FString::Printf(TEXT("B8 time target missed (logged only): cold %.1f ms / %.0f, warm %.1f ms / %.0f."), ToolGpuColdMs, ColdTargetMs, ToolGpuWarmMs, WarmTargetMs));
	}
	AddInfo(FString::Printf(TEXT("B8 GPU memory peak (RDG/RT-pool high-water, r.RDG.TransientAllocator 0, textures only): tool GenerateOutputs(4096) %.1f MiB, direct Face+Body request %.1f MiB."),
		ToolGpuPoolPeakKB / 1024.0, DirectGpuPoolPeakKB / 1024.0));
	AddInfo(FString::Printf(TEXT("B8 live GPU textures with the outputs alive: tool %+.1f MiB, direct %+.1f MiB (RHIGetTextureMemoryStats delta); RHI local memory %+.1f MiB (refreshed per frame)."),
		DeltaMiB(MemoryToolGpu.GpuTextures, MemoryBefore.GpuTextures), DeltaMiB(MemoryDirectGpu.GpuTextures, MemoryBefore.GpuTextures),
		DeltaMiB(MemoryToolGpu.GpuUsedLocal, MemoryBefore.GpuUsedLocal)));

	// ---- Release: the outputs are gone after GC (obj list class=TextureRenderTarget2D unchanged). ----
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	FlushRenderingCommands();
	const int32 TargetsAfter = CountRenderTargets();
	const FMemorySample MemoryAfter = FMemorySample::Take();
	AddInfo(FString::Printf(TEXT("TextureRenderTarget2D objects: %d before, %d after release; device used after release %+.1f MiB vs before."),
		TargetsBefore, TargetsAfter, DeltaMiB(MemoryAfter.GpuUsedLocal, MemoryBefore.GpuUsedLocal)));
	TestEqual(TEXT("TextureRenderTarget2D count is unchanged after the outputs are released"), TargetsAfter, TargetsBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkOutput4KTest, "CharacterCreationTools.TattooBuilder.Benchmark.Output4K",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderBenchmarkOutput4KTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::OutputTests;

	if (!CheckGpuBackendPossible(*this))
	{
		return false;
	}
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> BodyData(UE::CharacterEditTools::Tattoo::Tests::MakeBodyLikeSurfaceData(TestBodyId));
	if (!TestNotNull(TEXT("Synthetic body-like surface data"), BodyData.Get()))
	{
		return false;
	}
	FText Error;
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = FCharacterTattooBuilderUVTransferBuffers::FindOrCreate(BodyData.Get(), &Error);
	if (!TestTrue(FString::Printf(TEXT("Synthetic body transfer buffers (%s)"), *Error.ToString()), Transfer.IsValid()))
	{
		return false;
	}

	const FArtworkSet Artwork;
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config = MakeConfig(BodyData.Get());
	const int32 Gutter = Config->GetGutterPixels(OutputResolution);
	// Layers per surface; the total is twice that (the 50-layer reference row = 25 Face + 25 Body).
	const int32 LayerCounts[] = { 1, 5, 25 };
	constexpr int32 ReferenceLayersPerSurface = 25;
	constexpr int32 GpuWarmSamples = 5;
	constexpr int32 CpuWarmSamples = 3;

	struct FRow
	{
		FString Path;
		FString Backend;
		int32 Layers = 0;
		FString Phase;
		FSeries Ms;
		FSeries GameThreadMs;
		/** RDG/RT-pool high-water of one untimed call of this configuration (MeasurePoolPeakKB), MiB. */
		double PoolPeakMiB = 0.0;
		double GpuTexMiB = 0.0;
		double CpuMemMiB = 0.0;
		double CpuPeakMiB = 0.0;
		FString Timing;
	};
	TArray<FRow> Rows;
	auto FindRow = [&Rows](const FString& InPath, const FString& InBackend, int32 InLayers, const FString& InPhase) -> const FRow*
	{
		return Rows.FindByPredicate([&](const FRow& InRow) { return InRow.Path == InPath && InRow.Backend == InBackend && InRow.Layers == InLayers && InRow.Phase == InPhase; });
	};
	auto Median = [&FindRow](const FString& InPath, const FString& InBackend, int32 InLayers, const FString& InPhase)
	{
		const FRow* Row = FindRow(InPath, InBackend, InLayers, InPhase);
		return Row ? Row->Ms.Median() : -1.0;
	};

	const double BenchmarkStart = FPlatformTime::Seconds();
	int64 Revision = 1000;
	auto SetPoolPeak = [&Rows](const FString& InPath, const FString& InBackend, int32 InLayers, uint32 InPeakKB)
	{
		for (FRow& Row : Rows)
		{
			if (Row.Path == InPath && Row.Backend == InBackend && Row.Layers == InLayers)
			{
				Row.PoolPeakMiB = InPeakKB / 1024.0;
			}
		}
	};
	for (const FString& Backend : { FString(TEXT("CPU")), FString(TEXT("GPU")) })
	{
		const bool bGpu = Backend == TEXT("GPU");
		const int32 WarmSamples = bGpu ? GpuWarmSamples : CpuWarmSamples;
		for (const int32 NumLayers : LayerCounts)
		{
			// Layers per surface: Face + Body each get NumLayers (as the Benchmark.Composite "Face+Body" row).
			const FCharacterTattooBuilderState State = MakeState(Artwork, NumLayers, NumLayers, 9000 + NumLayers);

			// Path "tool": a fresh tool (fresh compositor caches) per configuration; GenerateOutputs allocates its 4 targets each call.
#if WITH_EDITORONLY_DATA
			const bool bToolPath = true;
#else
			const bool bToolPath = bGpu;
#endif
			if (bToolPath)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				const FMemorySample Before = FMemorySample::Take();
				TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;
				ON_SCOPE_EXIT
				{
					if (Tool)
					{
						Tool->Shutdown();
					}
				};
				if (!MakeTool(*this, Config.Get(), State, bGpu ? ECharacterTattooBuilderBackend::GPU : ECharacterTattooBuilderBackend::CPU, Tool))
				{
					return false;
				}
				for (int32 Sample = 0; Sample <= WarmSamples; ++Sample)
				{
					const FString Phase = Sample == 0 ? TEXT("cold") : TEXT("warm");
					FScopedLogCounter MissingTransfer(TEXT("without transfer buffers"));
					TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
					const double Start = FPlatformTime::Seconds();
					const bool bGenerated = Tool->GenerateOutputs(OutputResolution, nullptr, Outputs, Error);
					const double Ms = 1000.0 * (FPlatformTime::Seconds() - Start);
					if (!TestTrue(FString::Printf(TEXT("tool %s %d layers GenerateOutputs: %s"), *Backend, NumLayers, *Error.ToString()), bGenerated))
					{
						return false;
					}
					if (MissingTransfer.Get() > 0)
					{
						AddError(FString::Printf(TEXT("tool %s %d+%d layers %s: the Body request carried no transfer buffers, so the Body map was cleared (BuildRequest regression)."),
							*Backend, NumLayers, NumLayers, *Phase));
					}
					const FMemorySample After = FMemorySample::Take();
					FRow* Row = Rows.FindByPredicate([&](const FRow& InRow) { return InRow.Path == TEXT("tool") && InRow.Backend == Backend && InRow.Layers == NumLayers && InRow.Phase == Phase; });
					if (!Row)
					{
						Row = &Rows.AddDefaulted_GetRef();
						Row->Path = TEXT("tool");
						Row->Backend = Backend;
						Row->Layers = NumLayers;
						Row->Phase = Phase;
						Row->Timing = TEXT("game thread wall around UCharacterEditTattooBuilderTool::GenerateOutputs(4096) (synchronous: targets + composite + flush)");
					}
					Row->Ms.Add(Ms);
					Row->GameThreadMs.Add(Ms);
					Row->GpuTexMiB = FMath::Max(Row->GpuTexMiB, DeltaMiB(After.GpuTextures, Before.GpuTextures));
					Row->CpuMemMiB = FMath::Max(Row->CpuMemMiB, DeltaMiB(After.CpuUsedPhysical, Before.CpuUsedPhysical));
					Row->CpuPeakMiB = FMath::Max(Row->CpuPeakMiB, DeltaMiB(After.CpuPeakUsedPhysical, Before.CpuPeakUsedPhysical));
					// Assembly releases the outputs after use; so does the benchmark (outside the timed region).
					Outputs.Reset();
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				}
				// Memory peak of this configuration: one more, untimed call (MeasurePoolPeakKB changes the RDG allocator).
				SetPoolPeak(TEXT("tool"), Backend, NumLayers, MeasurePoolPeakKB([&Tool, &Error]()
				{
					TArray<FCharacterTattooBuilderSurfaceOutput> Measured;
					Tool->GenerateOutputs(OutputResolution, nullptr, Measured, Error);
				}));
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}

			// Path "request": the Face + Body request with the synthetic transfer; fresh compositor per configuration.
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				const FMemorySample Before = FMemorySample::Take();
				TUniquePtr<FCharacterTattooBuilderGPUCompositor> Gpu;
				TUniquePtr<FCharacterTattooBuilderCPUCompositor> Cpu;
				ICharacterTattooBuilderCompositor* Compositor = nullptr;
				if (bGpu)
				{
					Gpu = MakeUnique<FCharacterTattooBuilderGPUCompositor>();
					Compositor = Gpu.Get();
				}
				else
				{
					Cpu = MakeUnique<FCharacterTattooBuilderCPUCompositor>(Artwork.Reader);
					Compositor = Cpu.Get();
				}
				FDirectRequest Direct;
				for (int32 Sample = 0; Sample <= WarmSamples; ++Sample)
				{
					const FString Phase = Sample == 0 ? TEXT("cold") : TEXT("warm");
					FCharacterTattooBuilderCompositeStats Stats;
					const double Start = FPlatformTime::Seconds();
					if (!TestTrue(FString::Printf(TEXT("request %s %d layers completes"), *Backend, NumLayers), Direct.Run(*Compositor, State, Transfer, Gutter, Revision++, &Stats)))
					{
						return false;
					}
					const double Ms = 1000.0 * (FPlatformTime::Seconds() - Start);
					const FMemorySample After = FMemorySample::Take();
					Direct.Release();
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
					FRow* Row = Rows.FindByPredicate([&](const FRow& InRow) { return InRow.Path == TEXT("request") && InRow.Backend == Backend && InRow.Layers == NumLayers && InRow.Phase == Phase; });
					if (!Row)
					{
						Row = &Rows.AddDefaulted_GetRef();
						Row->Path = TEXT("request");
						Row->Backend = Backend;
						Row->Layers = NumLayers;
						Row->Phase = Phase;
						Row->Timing = TEXT("game thread wall: 4 new 4K targets + Submit + Flush (Face native + synthetic Body transfer gutter 16)");
					}
					Row->Ms.Add(Ms);
					Row->GameThreadMs.Add(Stats.GameThreadMs);
					Row->GpuTexMiB = FMath::Max(Row->GpuTexMiB, DeltaMiB(After.GpuTextures, Before.GpuTextures));
					Row->CpuMemMiB = FMath::Max(Row->CpuMemMiB, DeltaMiB(After.CpuUsedPhysical, Before.CpuUsedPhysical));
					Row->CpuPeakMiB = FMath::Max(Row->CpuPeakMiB, DeltaMiB(After.CpuPeakUsedPhysical, Before.CpuPeakUsedPhysical));
				}
				SetPoolPeak(TEXT("request"), Backend, NumLayers, MeasurePoolPeakKB([&]()
				{
					FDirectRequest Measured;
					Measured.Run(*Compositor, State, Transfer, Gutter, Revision++, nullptr);
					Measured.Release();
				}));
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}
		}
	}

	// CSV.
	FString Csv = TEXT("path,backend,surface,resolution,layers_per_surface,layers_total,phase,samples,median_ms,p95_ms,min_ms,max_ms,game_thread_median_ms,rdg_pool_peak_mib,gpu_texture_delta_mib,cpu_rss_delta_mib,cpu_peak_delta_mib,timing\n");
	for (const FRow& Row : Rows)
	{
		Csv += FString::Printf(TEXT("%s,%s,Face+Body,%d,%d,%d,%s,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%.1f,%.1f,%.1f,%s\n"), *Row.Path, *Row.Backend, OutputResolution, Row.Layers, 2 * Row.Layers,
			*Row.Phase, Row.Ms.Values.Num(), Row.Ms.Median(), Row.Ms.P95(), Row.Ms.Min(), Row.Ms.Max(), Row.GameThreadMs.Median(), Row.PoolPeakMiB, Row.GpuTexMiB, Row.CpuMemMiB,
			Row.CpuPeakMiB, *Row.Timing);
	}

	// Decision row "4K output (Face + Body)": batch operation, judged on total time; GPU wins at >= 1.5x or when only it meets <= 2 s.
	// The row uses the tool path (what Assembly calls); builds without editor-only data have no CPU tool rows, so they use the request.
#if WITH_EDITORONLY_DATA
	const FString RowPath = TEXT("tool");
#else
	const FString RowPath = TEXT("request");
#endif
	const double CpuWarm = Median(RowPath, TEXT("CPU"), ReferenceLayersPerSurface, TEXT("warm"));
	const double GpuWarm = Median(RowPath, TEXT("GPU"), ReferenceLayersPerSurface, TEXT("warm"));
	const double CpuCold = Median(RowPath, TEXT("CPU"), ReferenceLayersPerSurface, TEXT("cold"));
	const double GpuCold = Median(RowPath, TEXT("GPU"), ReferenceLayersPerSurface, TEXT("cold"));
	FString Winner = TEXT("n/a");
	if (CpuWarm >= 0.0 && GpuWarm >= 0.0)
	{
		const bool bGpuFaster = GpuWarm * GpuWinFactor <= CpuWarm;
		const bool bOnlyGpuMeetsTarget = GpuWarm <= ColdTargetMs && CpuWarm > ColdTargetMs;
		Winner = bGpuFaster ? TEXT("GPU (>= 1.5x faster end to end)") : bOnlyGpuMeetsTarget ? TEXT("GPU (only GPU meets <= 2 s)") : TEXT("CPU (within 1.5x)");
	}
	const FRow* GpuRow = FindRow(RowPath, TEXT("GPU"), ReferenceLayersPerSurface, TEXT("warm"));
	const FRow* CpuRow = FindRow(RowPath, TEXT("CPU"), ReferenceLayersPerSurface, TEXT("warm"));

	FString Md;
	Md += TEXT("# Tattoo builder 4K output benchmark (S2-D, Benchmark.Output4K)\n\n");
	Md += FString::Printf(TEXT("- Date: %s\n- GPU: %s (RHI %s)\n- CPU: %s, %d logical cores\n"), *FDateTime::Now().ToIso8601(), *GRHIAdapterName,
		GDynamicRHI ? GDynamicRHI->GetName() : TEXT("?"), *FPlatformMisc::GetCPUBrand().TrimStartAndEnd(), FPlatformMisc::NumberOfCoresIncludingHyperthreads());
	Md += FString::Printf(TEXT("- 4096^2, Face (native) + Body (synthetic 16-island transfer, %d triangles, gutter %d), N layers per surface (2N in total), %d px seeded artwork x %d.\n"),
		Transfer->GetNumTriangles(), Gutter, ArtworkSize, NumArtworks);
	Md += FString::Printf(TEXT("- Samples: 1 cold (fresh tool / compositor) + %d warm (GPU) / %d warm (CPU). Times are game-thread wall clock around the synchronous call (targets, composite, flush).\n"),
		GpuWarmSamples, CpuWarmSamples);
	Md += TEXT("- tool = UCharacterEditTattooBuilderTool::GenerateOutputs(4096); request = the same request submitted to the compositor directly with the synthetic Body transfer.\n");
	Md += TEXT("- tool cold = the first 4K call of a fresh tool; Initialize/SetCompositorBackend already ran one 256 px realtime update (shaders and artwork warm). request cold = first call of a fresh compositor (transfer buffer upload + 4K coverage maps built).\n");
	Md += TEXT("- Memory: RDG/RT-pool peak = high-water mark of GRenderTargetPool over one extra, untimed call per configuration with r.RDG.TransientAllocator 0 (every RDG graph texture then comes from the pool; the pool is trimmed before the call and frees nothing inside it), textures only, the outputs included; GPU textures = RHIGetTextureMemoryStats delta right after the call (live targets); CPU = process RSS delta.\n\n");
	Md += TEXT("| Path | Backend | Layers (Face + Body) | Cold ms | Warm median ms | Warm p95 ms | RDG/RT-pool peak MiB | GPU texture delta MiB | CPU RSS delta MiB |\n|---|---|---|---|---|---|---|---|---|\n");
	for (const FString& Path : { FString(TEXT("tool")), FString(TEXT("request")) })
	{
		for (const FString& Backend : { FString(TEXT("CPU")), FString(TEXT("GPU")) })
		{
			for (const int32 NumLayers : LayerCounts)
			{
				const FRow* Cold = FindRow(Path, Backend, NumLayers, TEXT("cold"));
				const FRow* Warm = FindRow(Path, Backend, NumLayers, TEXT("warm"));
				if (!Cold && !Warm)
				{
					continue;
				}
				Md += FString::Printf(TEXT("| %s | %s | %d (%d + %d) | %s | %s | %s | %.1f | %.1f | %.1f |\n"), *Path, *Backend, 2 * NumLayers, NumLayers, NumLayers,
					*Fmt(Cold ? Cold->Ms.Median() : -1.0), *Fmt(Warm ? Warm->Ms.Median() : -1.0), *Fmt(Warm ? Warm->Ms.P95() : -1.0),
					FMath::Max(Cold ? Cold->PoolPeakMiB : 0.0, Warm ? Warm->PoolPeakMiB : 0.0), FMath::Max(Cold ? Cold->GpuTexMiB : 0.0, Warm ? Warm->GpuTexMiB : 0.0),
					FMath::Max(Cold ? Cold->CpuMemMiB : 0.0, Warm ? Warm->CpuMemMiB : 0.0));
			}
		}
	}
	Md += TEXT("\n## Plan §4.2 row\n\n| Operation | CPU (ms) | GPU (ms) | Game thread CPU / GPU (ms) | Winner | Notes |\n|---|---|---|---|---|---|\n");
	Md += FString::Printf(TEXT("| 4K output (Face + Body) | %s warm (%s cold) | %s warm (%s cold) | %s / %s | %s | 50 layers (25 Face + 25 Body, B8), %s path; target <= 2 s GPU; GPU RDG/RT-pool peak %.0f MiB, CPU RSS delta %.0f MiB |\n"),
		*Fmt(CpuWarm), *Fmt(CpuCold), *Fmt(GpuWarm), *Fmt(GpuCold), *Fmt(CpuRow ? CpuRow->GameThreadMs.Median() : -1.0), *Fmt(GpuRow ? GpuRow->GameThreadMs.Median() : -1.0),
		*Winner, *RowPath, GpuRow ? GpuRow->PoolPeakMiB : 0.0, CpuRow ? CpuRow->CpuMemMiB : 0.0);
	Md += FString::Printf(TEXT("\nTotal benchmark time: %.1f s.\n"), FPlatformTime::Seconds() - BenchmarkStart);

	const FString SavedDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"), TEXT("Benchmarks"));
	IFileManager::Get().MakeDirectory(*SavedDir, true);
	const FString ArtifactDir = GetArtifactDir();
	for (const FString& Dir : { SavedDir, ArtifactDir })
	{
		FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(Dir, TEXT("output4k.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		FFileHelper::SaveStringToFile(Md, *FPaths::Combine(Dir, TEXT("output4k.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	AddInfo(FString::Printf(TEXT("Benchmark written to %s and %s (output4k.csv, output4k.md)."), *SavedDir, *ArtifactDir));
	AddInfo(FString::Printf(TEXT("4K output (Face + Body), 50 layers (25 + 25), %s path: CPU %s ms, GPU %s ms (warm medians); cold CPU %s / GPU %s; winner %s; GPU RDG/RT-pool peak %.1f MiB."),
		*RowPath, *Fmt(CpuWarm), *Fmt(GpuWarm), *Fmt(CpuCold), *Fmt(GpuCold), *Winner, GpuRow ? GpuRow->PoolPeakMiB : 0.0));
	// Only a sanity assertion: every configuration produced timings.
	TestTrue(TEXT("every configuration has a warm timing"), CpuWarm >= 0.0 && GpuWarm >= 0.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
