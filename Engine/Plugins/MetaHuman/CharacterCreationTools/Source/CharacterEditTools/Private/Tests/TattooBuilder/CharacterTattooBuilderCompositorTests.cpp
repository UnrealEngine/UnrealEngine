// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "RHIGlobals.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"

namespace UE::CharacterEditTools::Tattoo::CompositorTests
{
	/** Prototype validation.py / transfer_validation.py tolerance. */
	static constexpr float GoldenTolerance = 0.003f;
	/** CPU vs GPU agreement: per-channel mean abs error <= 1/255 and max diff <= 4/255 on >= 99.9 % of pixels. */
	static constexpr double AgreementMeanAbs = 1.0 / 255.0;
	static constexpr float AgreementMaxDiff = 4.0f / 255.0f;
	static constexpr double AgreementFraction = 0.999;

	/** The prototype fixtures (validation.py fixture(): 4x4 sRGB BGRA). */
	struct FFixtures
	{
		TStrongObjectPtr<UTexture2D> Red;
		TStrongObjectPtr<UTexture2D> Blue;
		TStrongObjectPtr<UTexture2D> TransparentBlue;
		TStrongObjectPtr<UTexture2D> Grey;
		TStrongObjectPtr<UTexture2D> SoftRed;
		TStrongObjectPtr<UTexture2D> White;

		FFixtures()
		{
			auto Solid = [](const FColor& InColor)
			{
				TArray<FColor> Pixels;
				Pixels.Init(InColor, 16);
				return MakeTexture(Pixels, 4);
			};
			Red.Reset(Solid(FColor(255, 0, 0, 255)));
			Blue.Reset(Solid(FColor(0, 0, 255, 255)));
			TransparentBlue.Reset(Solid(FColor(0, 0, 255, 0)));
			Grey.Reset(Solid(FColor(128, 128, 128, 255)));
			SoftRed.Reset(Solid(FColor(255, 0, 0, 51)));
			White.Reset(Solid(FColor(255, 255, 255, 255)));
			FlushRenderingCommands();
		}
	};

	/** Colour rgb + alpha target r at a pixel. */
	static FLinearColor SampleResult(const TArray<FLinearColor>& InColor, const TArray<FLinearColor>& InAlpha, int32 InResolution, int32 InX, int32 InY)
	{
		const int32 Index = InY * InResolution + InX;
		return FLinearColor(InColor[Index].R, InColor[Index].G, InColor[Index].B, InAlpha[Index].R);
	}

	static float MaxError(const FLinearColor& InA, const FLinearColor& InB)
	{
		return FMath::Max(FMath::Max(FMath::Abs(InA.R - InB.R), FMath::Abs(InA.G - InB.G)), FMath::Max(FMath::Abs(InA.B - InB.B), FMath::Abs(InA.A - InB.A)));
	}

	/** The backends under test: CPU always, GPU when it can render. */
	static TArray<TSharedRef<ICharacterTattooBuilderCompositor>> MakeBackends(FAutomationTestBase& InTest, TSharedPtr<const ICharacterTattooBuilderArtworkReader> InReader = nullptr)
	{
		TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends;
		Backends.Add(MakeShared<FCharacterTattooBuilderCPUCompositor>(InReader));
		if (FCharacterTattooBuilderGPUCompositor::IsAvailable())
		{
			Backends.Add(MakeShared<FCharacterTattooBuilderGPUCompositor>());
		}
		else
		{
			InTest.AddWarning(TEXT("The GPU compositor is not available on this RHI; only the CPU backend is checked (GPU part skipped)."));
		}
		return Backends;
	}

	/** Runs one surface on a backend and reads both targets back (null RHI: the CPU reference's maps, nothing to read back). */
	static bool RunSurface(ICharacterTattooBuilderCompositor& InCompositor, FCharacterTattooBuilderSurfaceRequest&& InSurface, int64 InRevision,
		TArray<FLinearColor>& OutColor, TArray<FLinearColor>& OutAlpha)
	{
		if (GUsingNullRHI && InCompositor.GetBackend() == ECharacterTattooBuilderBackend::CPU)
		{
			UE::CharacterEditTools::Tattoo::CPU::FMaps Maps;
			if (!static_cast<FCharacterTattooBuilderCPUCompositor&>(InCompositor).CompositeSurface(InSurface, Maps))
			{
				return false;
			}
			OutColor = MoveTemp(Maps.Color);
			OutAlpha = MoveTemp(Maps.Alpha);
			return true;
		}
		UTextureRenderTarget2D* Color = InSurface.ColorTarget;
		UTextureRenderTarget2D* Alpha = InSurface.AlphaTarget;
		FCharacterTattooBuilderCompositeRequest Request;
		Request.Revision = InRevision;
		Request.Surfaces.Add(MoveTemp(InSurface));
		const bool bDone = SubmitAndWait(InCompositor, MoveTemp(Request));
		return bDone && ReadTarget(Color, OutColor) && ReadTarget(Alpha, OutAlpha);
	}

	/** Prototype transfer_validation.py synthetic correspondence: src quads -> dst quads (asymmetric, two islands). */
	static TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> MakeSyntheticTransfer()
	{
		TArray<FVector2f> Source;
		AppendQuad(Source, 0.1f, 0.1f, 0.5f, 0.9f);
		AppendQuad(Source, 0.5f, 0.1f, 0.9f, 0.9f);
		TArray<FVector2f> Target;
		AppendQuad(Target, 0.1f, 0.1f, 0.4f, 0.4f);
		AppendQuad(Target, 0.6f, 0.6f, 0.9f, 0.9f);
		return FCharacterTattooBuilderUVTransferBuffers::Create(TEXT("Synthetic"), MoveTemp(Source), MoveTemp(Target));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorGoldenTest, "CharacterCreationTools.TattooBuilder.Compositor.Golden",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCompositorGoldenTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	constexpr int32 Resolution = 64;
	const FFixtures Fixtures;
	auto L = [](const TStrongObjectPtr<UTexture2D>& InTexture, float InOpacity = 1.0f, FVector2f InCenter = FVector2f(0.5f, 0.5f), FVector2f InSize = FVector2f(1.0f, 1.0f))
	{
		return MakeCompositeLayer(InTexture.Get(), InOpacity, InCenter, InSize);
	};

	struct FCase
	{
		const TCHAR* Name;
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		FLinearColor Expected;
	};
	// validation.py cases. Hidden layers never reach the compositor (the tool sends contributing layers only).
	const TArray<FCase> Cases = {
		{ TEXT("single_10_percent"), { L(Fixtures.Red, 0.1f) }, FLinearColor(1.0f, 0.0f, 0.0f, 0.1f) },
		{ TEXT("linear_srgb"), { L(Fixtures.Grey, 0.1f) }, FLinearColor(0.2158605f, 0.2158605f, 0.2158605f, 0.1f) },
		{ TEXT("source_alpha_times_opacity"), { L(Fixtures.SoftRed, 0.5f) }, FLinearColor(1.0f, 0.0f, 0.0f, 0.1f) },
		{ TEXT("two_50_percent"), { L(Fixtures.Red, 0.5f), L(Fixtures.Blue, 0.5f) }, FLinearColor(1.0f / 3.0f, 0.0f, 2.0f / 3.0f, 0.5f) },
		{ TEXT("zero_opacity"), { L(Fixtures.Red), L(Fixtures.Blue, 0.0f) }, FLinearColor(1.0f, 0.0f, 0.0f, 1.0f) },
		{ TEXT("transparent_source"), { L(Fixtures.Red), L(Fixtures.TransparentBlue) }, FLinearColor(1.0f, 0.0f, 0.0f, 1.0f) },
		{ TEXT("hidden_layer"), { L(Fixtures.Red) }, FLinearColor(1.0f, 0.0f, 0.0f, 1.0f) },
		{ TEXT("sixty_five"), { L(Fixtures.Red, 0.6f), L(Fixtures.Blue, 0.05f) }, FLinearColor(0.57f / 0.62f, 0.0f, 0.05f / 0.62f, 0.6f) },
		{ TEXT("reversed_order"), { L(Fixtures.Blue, 0.5f), L(Fixtures.Red, 0.5f) }, FLinearColor(2.0f / 3.0f, 0.0f, 1.0f / 3.0f, 0.5f) },
		{ TEXT("empty"), {}, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f) },
		{ TEXT("outside_placement"), { L(Fixtures.Red, 1.0f, FVector2f(0.1f, 0.1f), FVector2f(0.1f, 0.1f)) }, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f) },
		{ TEXT("repeat_two_50"), { L(Fixtures.Red, 0.5f), L(Fixtures.Blue, 0.5f) }, FLinearColor(1.0f / 3.0f, 0.0f, 2.0f / 3.0f, 0.5f) },
	};

	bool bAllPassed = true;
	int64 Revision = 1;
	for (const TSharedRef<ICharacterTattooBuilderCompositor>& Backend : MakeBackends(*this))
	{
		const FString BackendName = UEnum::GetValueAsString(Backend->GetBackend());
		for (const FCase& Case : Cases)
		{
			// A fresh target pair per case, like the prototype's fresh Baker per case.
			const FTargets Targets(Resolution);
			TArray<FLinearColor> Color;
			TArray<FLinearColor> Alpha;
			if (!RunSurface(*Backend, MakeSurfaceRequest(TEXT("Face"), Resolution, Case.Layers, Targets), Revision++, Color, Alpha))
			{
				AddError(FString::Printf(TEXT("%s %s: the composite did not complete or could not be read back."), *BackendName, Case.Name));
				bAllPassed = false;
				continue;
			}
			const FLinearColor Actual = SampleResult(Color, Alpha, Resolution, Resolution / 2, Resolution / 2);
			const float Error = MaxError(Actual, Case.Expected);
			AddInfo(FString::Printf(TEXT("%s %-27s expected %s actual %s error %.5f"), *BackendName, Case.Name, *Case.Expected.ToString(), *Actual.ToString(), Error));
			if (Error > GoldenTolerance)
			{
				AddError(FString::Printf(TEXT("%s golden case %s: error %.5f > %.3f (expected %s, got %s)."), *BackendName, Case.Name, Error, GoldenTolerance,
					*Case.Expected.ToString(), *Actual.ToString()));
				bAllPassed = false;
			}
		}

		// Readiness probe (baker.assert_ready): two white layers at .25 and .5 through a quad transfer with gutter 2.
		{
			TArray<FVector2f> Quad;
			AppendQuad(Quad, 0.2f, 0.2f, 0.8f, 0.8f);
			TArray<FVector2f> QuadCopy = Quad;
			const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = FCharacterTattooBuilderUVTransferBuffers::Create(TEXT("ReadinessQuad"), MoveTemp(Quad), MoveTemp(QuadCopy));
			const FTargets Targets(Resolution);
			TArray<FLinearColor> Color;
			TArray<FLinearColor> Alpha;
			const bool bRan = RunSurface(*Backend, MakeSurfaceRequest(TEXT("Body"), Resolution, { L(Fixtures.White, 0.25f), L(Fixtures.White, 0.5f) }, Targets, Transfer, 2),
				Revision++, Color, Alpha);
			if (!bRan)
			{
				AddError(FString::Printf(TEXT("%s readiness probe: the composite did not complete."), *BackendName));
				bAllPassed = false;
			}
			else
			{
				struct FProbe
				{
					int32 X;
					int32 Y;
					FLinearColor Expected;
				};
				const FProbe Probes[] = { { 32, 32, FLinearColor(1, 1, 1, 0.5f) }, { 11, 32, FLinearColor(1, 1, 1, 0.5f) }, { 2, 2, FLinearColor(0, 0, 0, 0) } };
				for (const FProbe& Probe : Probes)
				{
					const FLinearColor Actual = SampleResult(Color, Alpha, Resolution, Probe.X, Probe.Y);
					const float Error = MaxError(Actual, Probe.Expected);
					AddInfo(FString::Printf(TEXT("%s readiness (%d,%d) expected %s actual %s error %.5f"), *BackendName, Probe.X, Probe.Y,
						*Probe.Expected.ToString(), *Actual.ToString(), Error));
					if (Error > GoldenTolerance)
					{
						AddError(FString::Printf(TEXT("%s readiness probe at (%d,%d): error %.5f > %.3f."), *BackendName, Probe.X, Probe.Y, Error, GoldenTolerance));
						bAllPassed = false;
					}
				}
			}
		}
	}
	return bAllPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorCpuVsGpuTest, "CharacterCreationTools.TattooBuilder.Compositor.CpuVsGpu",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderCompositorCpuVsGpuTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		// A visible skip on an unsupported platform, a failure on a real RHI.
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("A6 (CPU vs GPU)"));
	}

	constexpr int32 Resolution = 2048;
	constexpr int32 ArtworkSize = 64;
	constexpr int32 NumArtworks = 8;

	// Seeded artwork, read by the CPU backend through the in-memory test reader (the GPU samples the same texels).
	const TSharedRef<FCharacterTattooBuilderInMemoryArtworkReader> Reader = MakeShared<FCharacterTattooBuilderInMemoryArtworkReader>();
	TArray<TStrongObjectPtr<UTexture2D>> Artworks;
	for (int32 Index = 0; Index < NumArtworks; ++Index)
	{
		const TArray<FColor> Pixels = MakePatternPixels(1000 + Index, ArtworkSize);
		UTexture2D* Texture = MakeTexture(Pixels, ArtworkSize);
		Reader->Add(Texture, MakeImage(Pixels, ArtworkSize));
		Artworks.Emplace(Texture);
	}
	FlushRenderingCommands();

	FCharacterTattooBuilderCPUCompositor Cpu(Reader);
	FCharacterTattooBuilderGPUCompositor Gpu;
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = MakeSyntheticTransfer();

	struct FStack
	{
		int32 NumLayers;
		int32 Seed;
		bool bTransfer;
	};
	const FStack Stacks[] = { { 1, 11, false }, { 10, 22, false }, { 50, 33, false }, { 10, 44, true } };

	bool bAllPassed = true;
	int64 Revision = 1;
	for (const FStack& Stack : Stacks)
	{
		FRandomStream Random(Stack.Seed);
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		for (int32 Index = 0; Index < Stack.NumLayers; ++Index)
		{
			Layers.Add(MakeCompositeLayer(Artworks[Random.RandRange(0, NumArtworks - 1)].Get(), Random.FRandRange(0.2f, 1.0f),
				FVector2f(Random.FRandRange(0.1f, 0.9f), Random.FRandRange(0.1f, 0.9f)),
				FVector2f(Random.FRandRange(0.05f, 0.5f), Random.FRandRange(0.05f, 0.5f)), Random.FRandRange(-180.0f, 180.0f)));
		}

		const FName Surface = Stack.bTransfer ? FName(TEXT("Body")) : FName(TEXT("Face"));
		const int32 Gutter = Resolution / 256;
		const FTargets CpuTargets(Resolution);
		const FTargets GpuTargets(Resolution);
		TArray<FLinearColor> CpuColor;
		TArray<FLinearColor> CpuAlpha;
		TArray<FLinearColor> GpuColor;
		TArray<FLinearColor> GpuAlpha;
		const bool bCpu = RunSurface(Cpu, MakeSurfaceRequest(Surface, Resolution, Layers, CpuTargets, Stack.bTransfer ? Transfer : nullptr, Gutter), Revision++, CpuColor, CpuAlpha);
		const bool bGpu = RunSurface(Gpu, MakeSurfaceRequest(Surface, Resolution, Layers, GpuTargets, Stack.bTransfer ? Transfer : nullptr, Gutter), Revision++, GpuColor, GpuAlpha);
		const FString Label = FString::Printf(TEXT("%d layers %s seed %d"), Stack.NumLayers, *Surface.ToString(), Stack.Seed);
		if (!bCpu || !bGpu)
		{
			AddError(FString::Printf(TEXT("%s: a backend did not complete (CPU %d, GPU %d)."), *Label, bCpu, bGpu));
			bAllPassed = false;
			continue;
		}

		int64 Covered = 0;
		for (const FLinearColor& Pixel : CpuAlpha)
		{
			Covered += Pixel.R > 0.0f ? 1 : 0;
		}

		for (int32 Map = 0; Map < 2; ++Map)
		{
			const TArray<FLinearColor>& A = Map == 0 ? CpuColor : CpuAlpha;
			const TArray<FLinearColor>& B = Map == 0 ? GpuColor : GpuAlpha;
			const TCHAR* MapName = Map == 0 ? TEXT("Color") : TEXT("Alpha");
			const FDiffStats Diff = CompareImages(A, B, AgreementMaxDiff);
			const double WorstMean = FMath::Max(FMath::Max(Diff.MeanAbs[0], Diff.MeanAbs[1]), FMath::Max(Diff.MeanAbs[2], Diff.MeanAbs[3]));
			const bool bPass = WorstMean <= AgreementMeanAbs && Diff.FractionWithinMax >= AgreementFraction;
			AddInfo(FString::Printf(TEXT("CpuVsGpu %s %s: mean abs (%.6f, %.6f, %.6f, %.6f) [limit %.6f], max %.6f, within 4/255: %.5f %% [limit 99.9 %%], covered %.2f %%"),
				*Label, MapName, Diff.MeanAbs[0], Diff.MeanAbs[1], Diff.MeanAbs[2], Diff.MeanAbs[3], AgreementMeanAbs, Diff.MaxAbs, Diff.FractionWithinMax * 100.0,
				100.0 * Covered / CpuAlpha.Num()));
			if (!bPass)
			{
				const FString Path = FPaths::Combine(GetArtifactDir(), FString::Printf(TEXT("TattooCpuVsGpu_%d_%s_%s_diff16.png"), Stack.NumLayers, *Surface.ToString(), MapName));
				SaveDiffPng(Path, A, B, Resolution);
				AddError(FString::Printf(TEXT("CpuVsGpu %s %s outside A6: worst mean abs %.6f (limit %.6f), within 4/255 %.5f %% (limit 99.9 %%). Diff x16: %s"),
					*Label, MapName, WorstMean, AgreementMeanAbs, Diff.FractionWithinMax * 100.0, *Path));
				bAllPassed = false;
			}
		}
		if (Covered == 0)
		{
			AddError(FString::Printf(TEXT("%s: nothing was composited; the comparison proves nothing."), *Label));
			bAllPassed = false;
		}
	}
	return bAllPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVTransferSyntheticTest, "CharacterCreationTools.TattooBuilder.UVTransfer.Synthetic",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVTransferSyntheticTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	// transfer_validation.py run_gpu at its default resolution, gutter round(resolution / 256).
	constexpr int32 Resolution = 1024;
	constexpr int32 Gutter = 4;
	const FFixtures Fixtures;
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = MakeSyntheticTransfer();
	if (!TestTrue(TEXT("Synthetic transfer buffers are valid"), Transfer.IsValid()))
	{
		return false;
	}

	// Validation of bad corner data (transfer.py rules).
	{
		FText Error;
		TestFalse(TEXT("Mismatched corner counts are refused"), FCharacterTattooBuilderUVTransferBuffers::Create(TEXT("Bad"), { FVector2f::ZeroVector }, {}, &Error).IsValid());
		TestFalse(TEXT("Corners outside the atlas are refused"), FCharacterTattooBuilderUVTransferBuffers::Create(TEXT("Bad"),
			{ FVector2f(0, 0), FVector2f(1.5f, 0), FVector2f(0, 1) }, { FVector2f(0, 0), FVector2f(1, 0), FVector2f(0, 1) }, &Error).IsValid());
	}

	auto L = [](const TStrongObjectPtr<UTexture2D>& InTexture, float InOpacity, FVector2f InCenter = FVector2f(0.5f, 0.5f), FVector2f InSize = FVector2f(1.0f, 1.0f))
	{
		return MakeCompositeLayer(InTexture.Get(), InOpacity, InCenter, InSize);
	};
	struct FSample
	{
		float U;
		float V;
		FLinearColor Expected;
	};
	struct FCase
	{
		const TCHAR* Name;
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		TArray<FSample> Samples;
	};
	const float R = static_cast<float>(Resolution);
	const TArray<FCase> Cases = {
		{ TEXT("single_10_percent"), { L(Fixtures.Red, 0.1f) },
			{ { 0.25f, 0.25f, FLinearColor(1, 0, 0, 0.1f) }, { 0.75f, 0.75f, FLinearColor(1, 0, 0, 0.1f) }, { 0.5f, 0.5f, FLinearColor(0, 0, 0, 0) } } },
		{ TEXT("two_50_percent"), { L(Fixtures.Red, 0.5f), L(Fixtures.Blue, 0.5f) }, { { 0.25f, 0.25f, FLinearColor(1.0f / 3.0f, 0, 2.0f / 3.0f, 0.5f) } } },
		{ TEXT("zero_opacity"), { L(Fixtures.Red, 0.1f), L(Fixtures.Blue, 0.0f) }, { { 0.25f, 0.25f, FLinearColor(1, 0, 0, 0.1f) } } },
		{ TEXT("asymmetric_orientation"), { L(Fixtures.Red, 1.0f, FVector2f(0.3f, 0.3f), FVector2f(0.4f, 0.4f)), L(Fixtures.Blue, 1.0f, FVector2f(0.7f, 0.7f), FVector2f(0.4f, 0.4f)) },
			{ { 0.25f, 0.175f, FLinearColor(1, 0, 0, 1) }, { 0.25f, 0.325f, FLinearColor(0, 0, 0, 0) }, { 0.75f, 0.675f, FLinearColor(0, 0, 0, 0) }, { 0.75f, 0.825f, FLinearColor(0, 0, 1, 1) } } },
		{ TEXT("cross_diffuse_seam"), { L(Fixtures.Red, 0.1f, FVector2f(0.5f, 0.5f), FVector2f(0.1f, 1.0f)) },
			{ { 0.39f, 0.25f, FLinearColor(1, 0, 0, 0.1f) }, { 0.61f, 0.75f, FLinearColor(1, 0, 0, 0.1f) } } },
		{ TEXT("clear_skin_and_gutter"), { L(Fixtures.Red, 1.0f, FVector2f(0.3f, 0.3f), FVector2f(0.4f, 0.4f)) },
			{ { 0.1f - 2.0f / R, 0.175f, FLinearColor(1, 0, 0, 1) }, { 0.1f - 2.0f / R, 0.325f, FLinearColor(0, 0, 0, 0) },
			  { 0.1f - (Gutter + 3) / R, 0.175f, FLinearColor(0, 0, 0, 0) }, { 0.25f, 0.325f, FLinearColor(0, 0, 0, 0) } } },
		{ TEXT("empty"), {}, { { 0.25f, 0.25f, FLinearColor(0, 0, 0, 0) }, { 0.75f, 0.75f, FLinearColor(0, 0, 0, 0) } } },
		{ TEXT("repeat"), { L(Fixtures.Red, 0.1f) }, { { 0.25f, 0.25f, FLinearColor(1, 0, 0, 0.1f) } } },
	};

	bool bAllPassed = true;
	int64 Revision = 1;
	TArray<TArray<FLinearColor>> FirstBackendColors;
	const TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends = MakeBackends(*this);
	for (int32 BackendIndex = 0; BackendIndex < Backends.Num(); ++BackendIndex)
	{
		ICharacterTattooBuilderCompositor& Backend = *Backends[BackendIndex];
		const FString BackendName = UEnum::GetValueAsString(Backend.GetBackend());
		for (int32 CaseIndex = 0; CaseIndex < Cases.Num(); ++CaseIndex)
		{
			const FCase& Case = Cases[CaseIndex];
			const FTargets Targets(Resolution);
			TArray<FLinearColor> Color;
			TArray<FLinearColor> Alpha;
			if (!RunSurface(Backend, MakeSurfaceRequest(TEXT("Body"), Resolution, Case.Layers, Targets, Transfer, Gutter), Revision++, Color, Alpha))
			{
				AddError(FString::Printf(TEXT("%s %s: the transfer did not complete or could not be read back."), *BackendName, Case.Name));
				bAllPassed = false;
				continue;
			}
			for (const FSample& Sample : Case.Samples)
			{
				const int32 X = static_cast<int32>(Sample.U * Resolution);
				const int32 Y = static_cast<int32>(Sample.V * Resolution);
				const FLinearColor Actual = SampleResult(Color, Alpha, Resolution, X, Y);
				const float Error = MaxError(Actual, Sample.Expected);
				AddInfo(FString::Printf(TEXT("%s %-23s (%d,%d) expected %s actual %s error %.5f"), *BackendName, Case.Name, X, Y,
					*Sample.Expected.ToString(), *Actual.ToString(), Error));
				if (Error > GoldenTolerance)
				{
					AddError(FString::Printf(TEXT("%s transfer case %s at (%d,%d): error %.5f > %.3f (expected %s, got %s)."), *BackendName, Case.Name, X, Y,
						Error, GoldenTolerance, *Sample.Expected.ToString(), *Actual.ToString()));
					bAllPassed = false;
				}
			}

			// Whole-image CPU vs GPU agreement of the transfer (the agreement thresholds), so the raster rules match off the sample points too.
			for (int32 Index = 0; Index < Color.Num(); ++Index)
			{
				Color[Index].A = Alpha[Index].R;
			}
			if (BackendIndex == 0)
			{
				FirstBackendColors.Add(MoveTemp(Color));
			}
			else if (FirstBackendColors.IsValidIndex(CaseIndex))
			{
				const FDiffStats Diff = CompareImages(FirstBackendColors[CaseIndex], Color, AgreementMaxDiff);
				const double WorstMean = FMath::Max(FMath::Max(Diff.MeanAbs[0], Diff.MeanAbs[1]), FMath::Max(Diff.MeanAbs[2], Diff.MeanAbs[3]));
				AddInfo(FString::Printf(TEXT("CPU vs %s %s: worst mean abs %.6f, max %.6f, within 4/255 %.5f %%"), *BackendName, Case.Name, WorstMean, Diff.MaxAbs,
					Diff.FractionWithinMax * 100.0));
				if (WorstMean > AgreementMeanAbs || Diff.FractionWithinMax < AgreementFraction)
				{
					const FString Path = FPaths::Combine(GetArtifactDir(), FString::Printf(TEXT("TattooTransfer_%s_diff16.png"), Case.Name));
					SaveDiffPng(Path, FirstBackendColors[CaseIndex], Color, Resolution);
					AddError(FString::Printf(TEXT("Transfer %s: CPU and %s disagree (worst mean abs %.6f, within 4/255 %.5f %%). Diff x16: %s"), Case.Name, *BackendName,
						WorstMean, Diff.FractionWithinMax * 100.0, *Path));
					bAllPassed = false;
				}
			}
		}
	}
	return bAllPassed;
}

#endif // WITH_DEV_AUTOMATION_TESTS
