// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Accumulate.h"
#include "TattooBuilder/CharacterTattooBuilderStampPasses.h"
#include "Misc/AutomationTest.h"
#include "RHIGlobals.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestUtils.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderStampBuffers.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampProjection.h"

/**
 * Stamp passes of both compositor backends: the "CPU" mode patch raster, the "GPU" mode projector depth pass, the ordered UV/stamp
 * graph with the mixed_baker merge on Transfer surfaces, the skin mask, the composite/target resolution mismatch and the cache bounds.
 */
namespace UE::CharacterEditTools::Tattoo::StampCompositorTests
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	/** CPU vs GPU tolerances. */
	static constexpr double CpuVsGpuMeanLimit = 1.0 / 255.0;
	static constexpr double CpuVsGpuWithinLimit = 0.999;
	/** Projector vs CPU reference tolerances. */
	static constexpr double ReferenceMeanLimit = 1.0 / 255.0;
	static constexpr double ReferenceWithinLimit = 0.995;
	static constexpr float WithinDiff = 4.0f / 255.0f;
	/** Prototype golden tolerance (validation.py). */
	static constexpr float StampGoldenTolerance = 0.003f;

	/** Solid or patterned artwork registered with the in-memory reader (the CPU backend never reads texture sources in these tests). */
	struct FArtworks
	{
		TSharedRef<FCharacterTattooBuilderInMemoryArtworkReader> Reader = MakeShared<FCharacterTattooBuilderInMemoryArtworkReader>();
		TArray<TStrongObjectPtr<UTexture2D>> Textures;

		UTexture2D* Add(const TArray<FColor>& InPixels, int32 InSize)
		{
			UTexture2D* Texture = MakeTexture(InPixels, InSize);
			Reader->Add(Texture, MakeImage(InPixels, InSize));
			Textures.Emplace(Texture);
			return Texture;
		}
		UTexture2D* AddSolid(const FColor& InColor, int32 InSize = 8)
		{
			TArray<FColor> Pixels;
			Pixels.Init(InColor, InSize * InSize);
			return Add(Pixels, InSize);
		}
	};

	/** CPU always; GPU when it renders (otherwise a visible warning). */
	static TArray<TSharedRef<ICharacterTattooBuilderCompositor>> MakeBackends(FAutomationTestBase& InTest, const FArtworks& InArtworks)
	{
		TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends;
		Backends.Add(MakeShared<FCharacterTattooBuilderCPUCompositor>(InArtworks.Reader));
		if (FCharacterTattooBuilderGPUCompositor::IsAvailable() && UE::CharacterEditTools::Shaders::IsTattooStampShadersAvailable())
		{
			Backends.Add(MakeShared<FCharacterTattooBuilderGPUCompositor>());
		}
		else
		{
			InTest.AddWarning(TEXT("Skipped the GPU backend: the tattoo stamp shaders are not available on this RHI (CPU backend only)."));
		}
		return Backends;
	}

	static FLinearColor PixelAt(const TArray<FLinearColor>& InColor, const TArray<FLinearColor>& InAlpha, int32 InResolution, int32 InX, int32 InY)
	{
		FLinearColor Value = InColor[InY * InResolution + InX];
		Value.A = InAlpha[InY * InResolution + InX].R;
		return Value;
	}

	static float StampMaxError(const FLinearColor& InA, const FLinearColor& InB)
	{
		return FMath::Max(FMath::Max(FMath::Abs(InA.R - InB.R), FMath::Abs(InA.G - InB.G)), FMath::Max(FMath::Abs(InA.B - InB.B), FMath::Abs(InA.A - InB.A)));
	}

	/** Identity TattooUV -> UV0 transfer of a mesh (the Body path with the mesh's own UVs as authoring UVs). */
	static TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> MakeIdentityTransfer(const FTestMesh& InMesh, const FString& InRevision)
	{
		TArray<FVector2f> UVs;
		for (const int32 Index : InMesh.Indices)
		{
			UVs.Add(InMesh.UVs[Index]);
		}
		return FCharacterTattooBuilderUVTransferBuffers::Create(InRevision, UVs, UVs);
	}

	static FCharacterTattooBuilderSurfaceRequest MakeStampSurface(FName InSurface, int32 InResolution, const FTargets& InTargets, TArray<FCharacterTattooBuilderCompositeLayer> InLayers,
		TArray<FCharacterTattooBuilderCompositeStamp> InStamps, TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> InTransfer = nullptr, int32 InGutter = 0)
	{
		FCharacterTattooBuilderSurfaceRequest Surface = MakeSurfaceRequest(InSurface, InResolution, MoveTemp(InLayers), InTargets, InTransfer, InGutter);
		Surface.Stamps = MoveTemp(InStamps);
		return Surface;
	}

	static void ReportDiff(FAutomationTestBase& InTest, const FString& InLabel, const FDiffStats& InStats, double InMeanLimit, double InWithinLimit,
		const TArray<FLinearColor>& InA, const TArray<FLinearColor>& InB, int32 InResolution)
	{
		const double WorstMean = FMath::Max(FMath::Max(InStats.MeanAbs[0], InStats.MeanAbs[1]), FMath::Max(InStats.MeanAbs[2], InStats.MeanAbs[3]));
		InTest.AddInfo(FString::Printf(TEXT("%s: mean abs (%.6f, %.6f, %.6f, %.6f) [limit %.6f], max %.6f, within 4/255 %.4f %% [limit %.2f %%]"), *InLabel,
			InStats.MeanAbs[0], InStats.MeanAbs[1], InStats.MeanAbs[2], InStats.MeanAbs[3], InMeanLimit, InStats.MaxAbs, InStats.FractionWithinMax * 100.0, InWithinLimit * 100.0));
		const bool bPass = WorstMean <= InMeanLimit && InStats.FractionWithinMax >= InWithinLimit;
		InTest.TestTrue(FString::Printf(TEXT("%s within the thresholds"), *InLabel), bPass);
		if (!bPass)
		{
			const FString Path = FPaths::Combine(GetArtifactDir(), FString::Printf(TEXT("StampDiff_%s.png"), *InLabel.Replace(TEXT(" "), TEXT("_")).Replace(TEXT("/"), TEXT("_"))));
			SaveDiffPng(Path, InA, InB, InResolution);
			InTest.AddInfo(FString::Printf(TEXT("Diff written to %s"), *Path));
		}
	}

	/** Saves a resolved map (colour over mid grey by its alpha) as an sRGB PNG artifact. */
	static void SaveMapPng(const FString& InName, const TArray<FLinearColor>& InColor, const TArray<FLinearColor>& InAlpha, int32 InResolution)
	{
		FImage Image(InResolution, InResolution, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		TArrayView64<FLinearColor> Pixels = Image.AsRGBA32F();
		const FLinearColor Grey(0.2f, 0.2f, 0.2f, 1.0f);
		for (int32 Index = 0; Index < InColor.Num() && Index < Pixels.Num(); ++Index)
		{
			const float A = InAlpha.IsValidIndex(Index) ? FMath::Clamp(InAlpha[Index].R, 0.0f, 1.0f) : 1.0f;
			Pixels[Index] = FLinearColor(InColor[Index].R * A + Grey.R * (1.0f - A), InColor[Index].G * A + Grey.G * (1.0f - A), InColor[Index].B * A + Grey.B * (1.0f - A), 1.0f);
		}
		FImage Srgb;
		Image.CopyTo(Srgb, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FImageUtils::SaveImageByExtension(*FPaths::Combine(GetArtifactDir(), InName + TEXT(".png")), Srgb);
	}

	/** A bumpy sheet (40 x 40 cm, heights up to ~1.5 cm) for random patches. */
	static FTestMesh MakeBumpyMesh(int32 InSeed)
	{
		FRandomStream Random(InSeed);
		const float Ax = Random.FRandRange(0.5f, 1.5f);
		const float Fx = Random.FRandRange(0.1f, 0.3f);
		const float Fy = Random.FRandRange(0.1f, 0.3f);
		return MakeParametricMesh(48, 48, [&](float InS, float InT, FVector3f& OutPosition, FVector3f& OutNormal)
		{
			const float X = FMath::Lerp(-20.0f, 20.0f, InS);
			const float Y = FMath::Lerp(20.0f, -20.0f, InT);
			OutPosition = FVector3f(X, Y, Ax * FMath::Sin(Fx * X) * FMath::Cos(Fy * Y));
			OutNormal = FVector3f(-Ax * Fx * FMath::Cos(Fx * X) * FMath::Cos(Fy * Y), Ax * Fy * FMath::Sin(Fx * X) * FMath::Sin(Fy * Y), 1.0f).GetSafeNormal();
		}, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f));
	}

	/** Surface point + normal of the bumpy mesh at a random vertex (projector centre). */
	static FCharacterTattooBuilderStampProjector MakeRandomProjector(const FTestMesh& InMesh, FRandomStream& InRandom)
	{
		const int32 Vertex = InRandom.RandRange(0, InMesh.Positions.Num() - 1);
		const float Size = InRandom.FRandRange(6.0f, 30.0f);
		const float Aspect = InRandom.FRandRange(0.6f, 1.4f);
		return MakeProjector(InMesh.Positions[Vertex], InMesh.Normals[Vertex], FVector3f(1.0f, 0.0f, 0.0f), FVector2f(Size, Size * Aspect),
			FMath::Clamp(Size * 0.3f, 0.5f, 6.0f), InRandom.FRandRange(0.1f, 0.6f), InRandom.FRandRange(-180.0f, 180.0f));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorPatchGoldenTest, "CharacterCreationTools.TattooBuilder.StampCompositor.PatchGolden",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderStampCompositorPatchGoldenTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	FArtworks Artworks;
	UTexture2D* White = Artworks.AddSolid(FColor::White);
	FlushRenderingCommands();
	const TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends = MakeBackends(*this, Artworks);

	// stamp_baker.assert_ready: a 20 cm square tilted so facing = 0.35, a 12 cm white stamp at opacity 0.5 -> alpha 0.5 * smoothstep(.25, .45, .35) = .25.
	constexpr int32 Resolution = 64;
	const FVector3f TiltedNormal(FMath::Sqrt(1.0f - 0.35f * 0.35f), 0.0f, 0.35f);
	const FTestMesh Square = MakeParametricMesh(1, 1, [&](float InS, float InT, FVector3f& OutPosition, FVector3f& OutNormal)
	{
		OutPosition = FVector3f(FMath::Lerp(-10.0f, 10.0f, InS), FMath::Lerp(-10.0f, 10.0f, InT), 0.0f);
		OutNormal = TiltedNormal;
	}, FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));
	// The prototype frame: right (1,0,0), up (0,1,0) on a surface whose UV V grows with +Y, so projector v = 1 - V.
	const FCharacterTattooBuilderStampProjector Projector = MakeProjector(FVector3f::ZeroVector, FVector3f(0.0f, 0.0f, 1.0f), FVector3f(1.0f, 0.0f, 0.0f), FVector2f(12.0f, 12.0f), 4.0f, 0.25f);
	const TSharedPtr<const FCharacterTattooBuilderStampPatch> Patch = ClipToProjector(Square, Projector);
	TestTrue(TEXT("The self-check patch has triangles"), Patch->TargetUVs.Num() >= 3);

	// mixed_baker.assert_ready: UV layer (white, .25) over UV [.2,.8]^2 through an identity transfer, a 4 cm stamp (.5) on top, gutter 2.
	const FTestMesh Mixed = MakeParametricMesh(1, 1, [&](float InS, float InT, FVector3f& OutPosition, FVector3f& OutNormal)
	{
		OutPosition = FVector3f(FMath::Lerp(-10.0f, 10.0f, InS), FMath::Lerp(-10.0f, 10.0f, InT), 0.0f);
		OutNormal = FVector3f(0.0f, 0.0f, 1.0f);
	}, FVector2f(0.2f, 0.2f), FVector2f(0.8f, 0.8f));
	const FCharacterTattooBuilderStampProjector SmallProjector = MakeProjector(FVector3f::ZeroVector, FVector3f(0.0f, 0.0f, 1.0f), FVector3f(1.0f, 0.0f, 0.0f), FVector2f(4.0f, 4.0f), 4.0f, 0.25f);
	const TSharedPtr<const FCharacterTattooBuilderStampPatch> SmallPatch = ClipToProjector(Mixed, SmallProjector);
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> MixedTransfer = MakeIdentityTransfer(Mixed, TEXT("StampGoldenMixed"));

	for (const TSharedRef<ICharacterTattooBuilderCompositor>& Backend : Backends)
	{
		const FString Name = UEnum::GetValueAsString(Backend->GetBackend());
		{
			FTargets Targets(Resolution);
			FCharacterTattooBuilderCompositeRequest Request;
			Request.Revision = 1;
			Request.Surfaces.Add(MakeStampSurface(TEXT("Face"), Resolution, Targets, {}, { MakePatchStamp(White, Patch, 0.5f, 0.25f, 0) }));
			TArray<TArray<FLinearColor>> Color;
			TArray<TArray<FLinearColor>> Alpha;
			if (!TestTrue(FString::Printf(TEXT("%s stamp self-check composites"), *Name), CompositeAndRead(*Backend, MoveTemp(Request), Color, Alpha)))
			{
				continue;
			}
			struct FColorProbe
			{
				int32 X;
				int32 Y;
				FLinearColor Expected;
			};
			const FColorProbe Probes[] = { { 32, 32, FLinearColor(1.0f, 1.0f, 1.0f, 0.25f) }, { 2, 2, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f) } };
			for (const FColorProbe& Probe : Probes)
			{
				const FLinearColor Actual = PixelAt(Color[0], Alpha[0], Resolution, Probe.X, Probe.Y);
				const float Error = StampMaxError(Actual, Probe.Expected);
				AddInfo(FString::Printf(TEXT("%s stamp_baker self-check (%d,%d) expected %s actual %s error %.5f"), *Name, Probe.X, Probe.Y, *Probe.Expected.ToString(), *Actual.ToString(), Error));
				TestTrue(FString::Printf(TEXT("%s stamp_baker self-check (%d,%d) within %.3f"), *Name, Probe.X, Probe.Y, StampGoldenTolerance), Error <= StampGoldenTolerance);
			}
		}
		{
			FTargets Targets(Resolution);
			FCharacterTattooBuilderCompositeRequest Request;
			Request.Revision = 2;
			FCharacterTattooBuilderCompositeLayer Layer = MakeCompositeLayer(White, 0.25f);
			Layer.StackIndex = 0;
			Request.Surfaces.Add(MakeStampSurface(TEXT("Body"), Resolution, Targets, { Layer }, { MakePatchStamp(White, SmallPatch, 0.5f, 0.25f, 1) }, MixedTransfer, 2));
			TArray<TArray<FLinearColor>> Color;
			TArray<TArray<FLinearColor>> Alpha;
			if (!TestTrue(FString::Printf(TEXT("%s mixed self-check composites"), *Name), CompositeAndRead(*Backend, MoveTemp(Request), Color, Alpha)))
			{
				continue;
			}
			struct FColorProbe
			{
				int32 X;
				int32 Y;
				FLinearColor Expected;
			};
			const FColorProbe Probes[] = { { 32, 32, FLinearColor(1.0f, 1.0f, 1.0f, 0.5f) }, { 19, 24, FLinearColor(1.0f, 1.0f, 1.0f, 0.25f) },
				{ 2, 2, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f) } };
			for (const FColorProbe& Probe : Probes)
			{
				const FLinearColor Actual = PixelAt(Color[0], Alpha[0], Resolution, Probe.X, Probe.Y);
				const float Error = StampMaxError(Actual, Probe.Expected);
				AddInfo(FString::Printf(TEXT("%s mixed_baker self-check (%d,%d) expected %s actual %s error %.5f"), *Name, Probe.X, Probe.Y, *Probe.Expected.ToString(), *Actual.ToString(), Error));
				TestTrue(FString::Printf(TEXT("%s mixed_baker self-check (%d,%d) within %.3f"), *Name, Probe.X, Probe.Y, StampGoldenTolerance), Error <= StampGoldenTolerance);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorPatchCpuVsGpuTest, "CharacterCreationTools.TattooBuilder.StampCompositor.PatchCpuVsGpu",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderStampCompositorPatchCpuVsGpuTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable() || !UE::CharacterEditTools::Shaders::IsTattooStampShadersAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("C6 (patch CPU vs GPU)"));
	}
	constexpr int32 Resolution = 2048;
	FArtworks Artworks;
	TArray<UTexture2D*> Patterns;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Patterns.Add(Artworks.Add(MakePatternPixels(900 + Index, 128), 128));
	}
	FlushRenderingCommands();
	FCharacterTattooBuilderCPUCompositor Cpu(Artworks.Reader);
	FCharacterTattooBuilderGPUCompositor Gpu;

	// 3 seeded patch sets (1, 10, 50 stamps), some under a UV layer run, on a bumpy sheet; Face (native) and Body (identity transfer).
	const int32 StampCounts[] = { 1, 10, 50 };
	for (int32 Set = 0; Set < 3; ++Set)
	{
		FRandomStream Random(4100 + Set);
		const FTestMesh Mesh = MakeBumpyMesh(4100 + Set);
		TArray<FCharacterTattooBuilderCompositeStamp> Stamps;
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		int32 Stack = 0;
		for (int32 Index = 0; Index < StampCounts[Set]; ++Index)
		{
			if (Index % 4 == 1)
			{
				FCharacterTattooBuilderCompositeLayer Layer = MakeCompositeLayer(Patterns[Random.RandRange(0, Patterns.Num() - 1)], Random.FRandRange(0.3f, 1.0f),
					FVector2f(Random.FRandRange(0.2f, 0.8f), Random.FRandRange(0.2f, 0.8f)), FVector2f(Random.FRandRange(0.1f, 0.3f), Random.FRandRange(0.1f, 0.3f)), Random.FRandRange(-180.0f, 180.0f));
				Layer.StackIndex = Stack++;
				Layers.Add(MoveTemp(Layer));
			}
			const FCharacterTattooBuilderStampProjector Projector = MakeRandomProjector(Mesh, Random);
			Stamps.Add(MakePatchStamp(Patterns[Random.RandRange(0, Patterns.Num() - 1)], ClipToProjector(Mesh, Projector), Random.FRandRange(0.3f, 1.0f), Projector.MinFacing, Stack++));
		}
		const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = MakeIdentityTransfer(Mesh, FString::Printf(TEXT("PatchCpuVsGpu%d"), Set));
		for (const bool bTransfer : { false, true })
		{
			FTargets Targets(Resolution);
			auto MakeRequest = [&]()
			{
				FCharacterTattooBuilderCompositeRequest Request;
				Request.Revision = 10 + Set;
				Request.Surfaces.Add(MakeStampSurface(bTransfer ? TEXT("Body") : TEXT("Face"), Resolution, Targets, Layers, Stamps, bTransfer ? Transfer : nullptr, bTransfer ? 8 : 0));
				return Request;
			};
			TArray<TArray<FLinearColor>> CpuColor;
			TArray<TArray<FLinearColor>> CpuAlpha;
			TArray<TArray<FLinearColor>> GpuColor;
			TArray<TArray<FLinearColor>> GpuAlpha;
			if (!TestTrue(TEXT("CPU composite"), CompositeAndRead(Cpu, MakeRequest(), CpuColor, CpuAlpha))
				|| !TestTrue(TEXT("GPU composite"), CompositeAndRead(Gpu, MakeRequest(), GpuColor, GpuAlpha)))
			{
				return false;
			}
			const TArray<FLinearColor> A = CombineColorAlpha(CpuColor[0], CpuAlpha[0]);
			const TArray<FLinearColor> B = CombineColorAlpha(GpuColor[0], GpuAlpha[0]);
			if (Set == 1)
			{
				SaveMapPng(FString::Printf(TEXT("TattooStamp_PatchSet1_%s_GPU"), bTransfer ? TEXT("Body") : TEXT("Face")), GpuColor[0], GpuAlpha[0], Resolution);
			}
			int64 Covered = 0;
			for (const FLinearColor& Pixel : A)
			{
				Covered += Pixel.A > 0.0f ? 1 : 0;
			}
			AddInfo(FString::Printf(TEXT("Set %d (%d stamps, %d UV layers, %s): %d patch triangles, covered %.2f %%"), Set, Stamps.Num(), Layers.Num(), bTransfer ? TEXT("Body") : TEXT("Face"),
				Algo::TransformAccumulate(Stamps, [](const FCharacterTattooBuilderCompositeStamp& InStamp) { return InStamp.Patch->TargetUVs.Num() / 3; }, 0), 100.0 * Covered / A.Num()));
			TestTrue(TEXT("The patches cover pixels"), Covered > 0);
			ReportDiff(*this, FString::Printf(TEXT("PatchCpuVsGpu set %d %s"), Set, bTransfer ? TEXT("Body") : TEXT("Face")), CompareImages(A, B, WithinDiff),
				CpuVsGpuMeanLimit, CpuVsGpuWithinLimit, A, B, Resolution);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorOrderedTest, "CharacterCreationTools.TattooBuilder.StampCompositor.Ordered",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderStampCompositorOrderedTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	FArtworks Artworks;
	UTexture2D* Red = Artworks.AddSolid(FColor::Red);
	UTexture2D* Green = Artworks.AddSolid(FColor::Green);
	UTexture2D* Blue = Artworks.AddSolid(FColor::Blue);
	FlushRenderingCommands();
	const TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends = MakeBackends(*this, Artworks);

	constexpr int32 Resolution = 256;
	const FTestMesh Sheet = MakeFlatMesh(FVector2f(-10.0f, -10.0f), FVector2f(10.0f, 10.0f), 0.0f, 4, FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = MakeIdentityTransfer(Sheet, TEXT("StampOrdered"));
	const FCharacterTattooBuilderStampProjector Projector = MakeProjector(FVector3f::ZeroVector, FVector3f(0.0f, 0.0f, 1.0f), FVector3f(1.0f, 0.0f, 0.0f), FVector2f(12.0f, 12.0f), 4.0f, 0.25f);
	const TSharedPtr<const FCharacterTattooBuilderStampPatch> Patch = ClipToProjector(Sheet, Projector);
	const TSharedPtr<FCharacterTattooBuilderStampPatch> EmptyPatch = MakeShared<FCharacterTattooBuilderStampPatch>();

	auto UV = [](UTexture2D* InArtwork, float InOpacity, int32 InStack)
	{
		FCharacterTattooBuilderCompositeLayer Layer = MakeCompositeLayer(InArtwork, InOpacity, FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f));
		Layer.StackIndex = InStack;
		return Layer;
	};
	struct FCase
	{
		const TCHAR* Name;
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		TArray<FCharacterTattooBuilderCompositeStamp> Stamps;
		FLinearColor Expected;
	};
	TArray<FCase> Cases;
	Cases.Add({ TEXT("stamp over UV"), { UV(Red, 0.5f, 0) }, { MakePatchStamp(Blue, Patch, 0.5f, 0.25f, 1) }, FLinearColor(1.0f / 3.0f, 0.0f, 2.0f / 3.0f, 0.5f) });
	Cases.Add({ TEXT("UV over stamp"), { UV(Red, 0.5f, 1) }, { MakePatchStamp(Blue, Patch, 0.5f, 0.25f, 0) }, FLinearColor(2.0f / 3.0f, 0.0f, 1.0f / 3.0f, 0.5f) });
	Cases.Add({ TEXT("UV run between stamps"), { UV(Green, 0.5f, 1) }, { MakePatchStamp(Red, Patch, 0.5f, 0.25f, 0), MakePatchStamp(Blue, Patch, 0.5f, 0.25f, 2) },
		FLinearColor(1.0f / 7.0f, 2.0f / 7.0f, 4.0f / 7.0f, 0.5f) });
	Cases.Add({ TEXT("two UV runs around a stamp"), { UV(Red, 0.5f, 0), UV(Blue, 0.5f, 2) }, { MakePatchStamp(Green, Patch, 0.5f, 0.25f, 1) },
		FLinearColor(1.0f / 7.0f, 2.0f / 7.0f, 4.0f / 7.0f, 0.5f) });
	Cases.Add({ TEXT("UV only (no transfer needed on Face)"), { UV(Red, 0.5f, 0) }, {}, FLinearColor(1.0f, 0.0f, 0.0f, 0.5f) });
	Cases.Add({ TEXT("empty document"), {}, {}, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f) });
	Cases.Add({ TEXT("transparent layers"), { UV(Red, 0.0f, 0) }, { MakePatchStamp(Blue, Patch, 0.0f, 0.25f, 1), MakePatchStamp(Blue, EmptyPatch, 1.0f, 0.25f, 2) },
		FLinearColor(0.0f, 0.0f, 0.0f, 0.0f) });

	int64 Revision = 100;
	for (const TSharedRef<ICharacterTattooBuilderCompositor>& Backend : Backends)
	{
		const FString Name = UEnum::GetValueAsString(Backend->GetBackend());
		for (const FCase& Case : Cases)
		{
			for (const bool bTransfer : { false, true })
			{
				FTargets Targets(Resolution);
				FCharacterTattooBuilderCompositeRequest Request;
				Request.Revision = ++Revision;
				Request.Surfaces.Add(MakeStampSurface(bTransfer ? TEXT("Body") : TEXT("Face"), Resolution, Targets, Case.Layers, Case.Stamps, bTransfer ? Transfer : nullptr, 2));
				TArray<TArray<FLinearColor>> Color;
				TArray<TArray<FLinearColor>> Alpha;
				if (!TestTrue(FString::Printf(TEXT("%s %s composites"), *Name, Case.Name), CompositeAndRead(*Backend, MoveTemp(Request), Color, Alpha)))
				{
					continue;
				}
				const FLinearColor Actual = PixelAt(Color[0], Alpha[0], Resolution, Resolution / 2, Resolution / 2);
				const float Error = StampMaxError(Actual, Case.Expected);
				AddInfo(FString::Printf(TEXT("%s %-5s %-36s expected %s actual %s error %.5f"), *Name, bTransfer ? TEXT("Body") : TEXT("Face"), Case.Name,
					*Case.Expected.ToString(), *Actual.ToString(), Error));
				TestTrue(FString::Printf(TEXT("%s %s %s within %.3f"), *Name, bTransfer ? TEXT("Body") : TEXT("Face"), Case.Name, StampGoldenTolerance), Error <= StampGoldenTolerance);
			}
		}
	}

	// The ordered graph equals the UV-only fast path for a single UV run (an empty stamp forces the ordered graph on the CPU backend).
	{
		FArtworks Patterns;
		UTexture2D* Pattern = Patterns.Add(MakePatternPixels(77, 64), 64);
		FlushRenderingCommands();
		FCharacterTattooBuilderCPUCompositor Cpu(Patterns.Reader);
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		FRandomStream Random(31);
		for (int32 Index = 0; Index < 6; ++Index)
		{
			FCharacterTattooBuilderCompositeLayer Layer = MakeCompositeLayer(Pattern, Random.FRandRange(0.3f, 1.0f), FVector2f(Random.FRandRange(0.2f, 0.8f), Random.FRandRange(0.2f, 0.8f)),
				FVector2f(Random.FRandRange(0.1f, 0.4f), Random.FRandRange(0.1f, 0.4f)), Random.FRandRange(-90.0f, 90.0f));
			Layer.StackIndex = Index;
			Layers.Add(MoveTemp(Layer));
		}
		FTargets Targets(Resolution);
		UE::CharacterEditTools::Tattoo::CPU::FMaps Fast;
		UE::CharacterEditTools::Tattoo::CPU::FMaps Ordered;
		Cpu.CompositeSurface(MakeStampSurface(TEXT("Body"), Resolution, Targets, Layers, {}, Transfer, 2), Fast);
		Cpu.CompositeSurface(MakeStampSurface(TEXT("Body"), Resolution, Targets, Layers, { MakePatchStamp(Pattern, EmptyPatch, 1.0f, 0.25f, 99) }, Transfer, 2), Ordered);
		const FDiffStats Stats = CompareImages(CombineColorAlpha(Fast.Color, Fast.Alpha), CombineColorAlpha(Ordered.Color, Ordered.Alpha), 1e-5f);
		AddInfo(FString::Printf(TEXT("Fast path vs ordered graph (one run, Body): max diff %.7f"), Stats.MaxAbs));
		TestTrue(TEXT("The ordered graph of a single UV run equals the S1 fast path"), Stats.MaxAbs <= 1e-5);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorSkinMaskTest, "CharacterCreationTools.TattooBuilder.StampCompositor.SkinMask",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderStampCompositorSkinMaskTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	FArtworks Artworks;
	UTexture2D* Red = Artworks.AddSolid(FColor::Red);
	FlushRenderingCommands();
	const TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends = MakeBackends(*this, Artworks);

	// Skin covers UV [.25,.75]^2 only; a UV layer covers the whole atlas. With gutter 2 (and 0) at 256 px, texels beyond skin + gutter are 0.
	constexpr int32 Resolution = 256;
	const FTestMesh Skin = MakeFlatMesh(FVector2f(-5.0f, -5.0f), FVector2f(5.0f, 5.0f), 0.0f, 2, FVector2f(0.25f, 0.25f), FVector2f(0.75f, 0.75f));
	for (const int32 Gutter : { 2, 0 })
	{
		const TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask = Skin.MakeSkinMask(FString::Printf(TEXT("SkinMaskTest%d"), Gutter), Gutter);
		for (const TSharedRef<ICharacterTattooBuilderCompositor>& Backend : Backends)
		{
			const FString Name = UEnum::GetValueAsString(Backend->GetBackend());
			FTargets Targets(Resolution);
			FCharacterTattooBuilderCompositeRequest Request;
			Request.Revision = 300 + Gutter;
			FCharacterTattooBuilderSurfaceRequest Surface = MakeStampSurface(TEXT("Face"), Resolution, Targets, { MakeCompositeLayer(Red, 1.0f) }, {});
			Surface.SkinMask = Mask;
			Request.Surfaces.Add(MoveTemp(Surface));
			TArray<TArray<FLinearColor>> Color;
			TArray<TArray<FLinearColor>> Alpha;
			if (!TestTrue(FString::Printf(TEXT("%s skin mask composites"), *Name), CompositeAndRead(*Backend, MoveTemp(Request), Color, Alpha)))
			{
				continue;
			}
			const int32 Edge = Resolution / 4;  // first skin column/row
			struct FAlphaProbe
			{
				int32 X;
				int32 Y;
				float Expected;
				const TCHAR* What;
			};
			const FAlphaProbe Probes[] = {
				{ Resolution / 2, Resolution / 2, 1.0f, TEXT("skin") },
				{ Edge - 1, Resolution / 2, Gutter > 0 ? 1.0f : 0.0f, TEXT("1 px outside skin (gutter)") },
				{ Edge - Gutter - 1, Resolution / 2, 0.0f, TEXT("just beyond the gutter") },
				{ 10, 10, 0.0f, TEXT("unused atlas space") } };
			for (const FAlphaProbe& Probe : Probes)
			{
				const float Actual = Alpha[0][Probe.Y * Resolution + Probe.X].R;
				AddInfo(FString::Printf(TEXT("%s gutter %d %s (%d,%d): alpha %.4f expected %.1f"), *Name, Gutter, Probe.What, Probe.X, Probe.Y, Actual, Probe.Expected));
				TestTrue(FString::Printf(TEXT("%s gutter %d %s"), *Name, Gutter, Probe.What), FMath::Abs(Actual - Probe.Expected) <= StampGoldenTolerance);
			}
		}
	}
	return true;
}

namespace UE::CharacterEditTools::Tattoo::StampCompositorTests
{
	/** One synthetic ProjectorVsReference scene: receiver surfaces, extra occluder meshes, one projector, the analytic hidden region. */
	struct FProjectorScene
	{
		FString Name;
		TArray<FName> SurfaceNames;
		TArray<FTestMesh> Receivers;
		TArray<FTestMesh> Occluders;
		FCharacterTattooBuilderStampProjector Projector;
		TArray<FProjectorRect> Hidden;
	};

	static TArray<FProjectorScene> MakeProjectorScenes()
	{
		TArray<FProjectorScene> Scenes;
		const FVector3f Up(0.0f, 0.0f, 1.0f);
		const FVector3f Right(1.0f, 0.0f, 0.0f);
		{
			// Partial disconnected occluder 1 cm above the left half: only the covered half loses ink.
			FProjectorScene& Scene = Scenes.AddDefaulted_GetRef();
			Scene.Name = TEXT("partial occluder");
			Scene.SurfaceNames = { TEXT("Face") };
			Scene.Receivers.Add(MakeFlatMesh(FVector2f(-12.0f, -12.0f), FVector2f(12.0f, 12.0f), 0.0f, 24, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f)));
			Scene.Occluders.Add(MakeFlatMesh(FVector2f(-8.0f, -8.0f), FVector2f(0.0f, 8.0f), 1.0f, 4, FVector2f(0.0f, 0.0f), FVector2f(0.01f, 0.01f)));
			Scene.Projector = MakeProjector(FVector3f::ZeroVector, Up, Right, FVector2f(12.0f, 12.0f), 3.6f, 0.25f);
			Scene.Hidden.Add({ FVector2f(-1.0f, -1.0f), FVector2f(0.5f, 2.0f) });
		}
		{
			// Sloping occluder through the receiver plane: only the region where it is nearer (x < 0) is removed.
			FProjectorScene& Scene = Scenes.AddDefaulted_GetRef();
			Scene.Name = TEXT("sloping occluder");
			Scene.SurfaceNames = { TEXT("Face") };
			Scene.Receivers.Add(MakeFlatMesh(FVector2f(-12.0f, -12.0f), FVector2f(12.0f, 12.0f), 0.0f, 24, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f)));
			Scene.Occluders.Add(MakeParametricMesh(6, 3, [](float InS, float InT, FVector3f& OutPosition, FVector3f& OutNormal)
			{
				const float X = FMath::Lerp(-8.0f, 4.0f, InS);
				OutPosition = FVector3f(X, FMath::Lerp(3.0f, -3.0f, InT), -0.4f * X);
				OutNormal = FVector3f(0.4f, 0.0f, 1.0f);
			}, FVector2f(0.0f, 0.0f), FVector2f(0.01f, 0.01f)));
			Scene.Projector = MakeProjector(FVector3f::ZeroVector, Up, Right, FVector2f(12.0f, 12.0f), 3.6f, 0.25f);
			Scene.Hidden.Add({ FVector2f(-1.0f, 0.25f), FVector2f(0.5f, 0.75f) });
		}
		{
			// Facing clip on a cylinder: the facing limit cuts across triangles (interpolated boundary), feathered alpha above it.
			FProjectorScene& Scene = Scenes.AddDefaulted_GetRef();
			Scene.Name = TEXT("facing clip");
			Scene.SurfaceNames = { TEXT("Face") };
			Scene.Receivers.Add(MakeParametricMesh(48, 24, [](float InS, float InT, FVector3f& OutPosition, FVector3f& OutNormal)
			{
				const float Theta = FMath::DegreesToRadians(FMath::Lerp(-85.0f, 85.0f, InS));
				OutPosition = FVector3f(8.0f * FMath::Sin(Theta), FMath::Lerp(10.0f, -10.0f, InT), 8.0f * FMath::Cos(Theta) - 8.0f);
				OutNormal = FVector3f(FMath::Sin(Theta), 0.0f, FMath::Cos(Theta));
			}, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f)));
			Scene.Projector = MakeProjector(FVector3f::ZeroVector, Up, Right, FVector2f(16.0f, 12.0f), 10.0f, 0.5f);
		}
		{
			// Seam: Face above y = 0, Body below, one projector across both (depth map shared by the two surfaces).
			FProjectorScene& Scene = Scenes.AddDefaulted_GetRef();
			Scene.Name = TEXT("seam");
			Scene.SurfaceNames = { TEXT("Face"), TEXT("Body") };
			Scene.Receivers.Add(MakeFlatMesh(FVector2f(-12.0f, 0.0f), FVector2f(12.0f, 12.0f), 0.0f, 16, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f)));
			Scene.Receivers.Add(MakeFlatMesh(FVector2f(-12.0f, -12.0f), FVector2f(12.0f, 0.0f), 0.0f, 16, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f)));
			Scene.Projector = MakeProjector(FVector3f(0.0f, 0.0f, 0.0f), Up, Right, FVector2f(12.0f, 12.0f), 3.6f, 0.25f, 30.0f);
		}
		return Scenes;
	}

	/** Surface data of a test mesh (geometry fields via FinalizeTestGeometry), for the CPU reference. */
	static UCharacterTattooBuilderSurfaceData* MakeSurfaceData(const FTestMesh& InMesh, const FString& InRevision)
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->Positions = InMesh.Positions;
		Data->Normals = InMesh.Normals;
		Data->UV0s = InMesh.UVs;
		Data->Indices = InMesh.Indices;
		Data->Revision = InRevision;
		Data->TopologyRevision = InRevision + TEXT("-topology");
		Data->GeometryRevision = InRevision + TEXT("-geometry");
		Data->PrototypeRevision = InRevision + TEXT("-prototype");
		UE::CharacterEditTools::Tattoo::Tests::FinalizeTestGeometry(Data);
		return Data;
	}

	/**
	 * The CPU reference (FCharacterTattooBuilderStampProjection::Project) on the scene: exact patches per receiver and the GPU-mode
	 * inputs (connected triangles, occluders). False with OutError when the CPU reference is not available or refuses the scene.
	 */
	static bool RunCPUReference(const FProjectorScene& InScene, TArray<TSharedPtr<const FCharacterTattooBuilderStampPatch>>& OutPatches, TArray<TArray<int32>>& OutConnected,
		TSharedPtr<const FCharacterTattooBuilderStampOccluders>& OutOccluders, FText& OutError)
	{
		// Occluder meshes become extra surfaces of the snapshot (every surface occludes; they are not connected to the anchor).
		TArray<TStrongObjectPtr<UCharacterTattooBuilderSurfaceData>> Datas;
		TArray<TSharedPtr<const FCharacterTattooBuilderSkinSurface>> Surfaces;
		TArray<FName> Names = InScene.SurfaceNames;
		TArray<const FTestMesh*> Meshes;
		for (const FTestMesh& Mesh : InScene.Receivers)
		{
			Meshes.Add(&Mesh);
		}
		for (int32 Index = 0; Index < InScene.Occluders.Num(); ++Index)
		{
			Meshes.Add(&InScene.Occluders[Index]);
			Names.Add(*FString::Printf(TEXT("Occluder%d"), Index));
		}
		for (int32 Index = 0; Index < Meshes.Num(); ++Index)
		{
			Datas.Emplace(MakeSurfaceData(*Meshes[Index], FString::Printf(TEXT("Reference-%s-%d"), *InScene.Name, Index)));
			TSharedPtr<FCharacterTattooBuilderSkinSurface> Surface = FCharacterTattooBuilderSkinSurface::Create(Names[Index], Datas.Last().Get(), {}, {}, OutError);
			if (!Surface)
			{
				return false;
			}
			Surfaces.Add(MoveTemp(Surface));
		}
		TArray<FText> Warnings;
		const TSharedPtr<const FCharacterTattooBuilderSkinSnapshot> Snapshot = FCharacterTattooBuilderSkinSnapshot::Create(MoveTemp(Surfaces), FCharacterTattooBuilderLimits().SeamEndpointToleranceCm, Warnings);
		if (!Snapshot)
		{
			OutError = Warnings.IsEmpty() ? FText::FromString(TEXT("no snapshot")) : Warnings[0];
			return false;
		}

		// Anchor: the receiver triangle containing the projector centre (first receiver), frame of the projector before rotation.
		const FTestMesh& Receiver = InScene.Receivers[0];
		const FCharacterTattooBuilderStampProjector& Projector = InScene.Projector;
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		for (int32 Triangle = 0; Triangle < Receiver.NumTriangles() && Anchor.Triangle == INDEX_NONE; ++Triangle)
		{
			const FVector3d A(Receiver.Positions[Receiver.Indices[Triangle * 3]]);
			const FVector3d B(Receiver.Positions[Receiver.Indices[Triangle * 3 + 1]]);
			const FVector3d C(Receiver.Positions[Receiver.Indices[Triangle * 3 + 2]]);
			const FVector3d P(Projector.Center);
			const FVector3d N = (B - A).Cross(C - A);
			const double Area = N.SquaredLength();
			if (Area <= 0.0)
			{
				continue;
			}
			const double W0 = (C - B).Cross(P - B).Dot(N) / Area;
			const double W1 = (A - C).Cross(P - C).Dot(N) / Area;
			const double W2 = 1.0 - W0 - W1;
			if (W0 >= -1e-9 && W1 >= -1e-9 && W2 >= -1e-9 && FMath::Abs((P - A).Dot(N.GetSafeNormal())) < 1e-4)
			{
				Anchor.Triangle = Triangle;
				Anchor.Barycentric = FVector(W0, W1, W2);
			}
		}
		if (Anchor.Triangle == INDEX_NONE)
		{
			OutError = FText::FromString(TEXT("the projector centre is not on the first receiver"));
			return false;
		}
		Anchor.Surface = InScene.SurfaceNames[0];
		Anchor.SurfaceRevision = Datas[0]->TopologyRevision;
		// Undo the test projector's rotation: the stamp's RotationDegrees re-applies it (c*R + s*U).
		const FVector3f N = Projector.Normal;
		const FVector3f R0 = (FVector3f(1.0f, 0.0f, 0.0f) - N * N.X).GetSafeNormal();
		Anchor.Normal = FVector(N);
		Anchor.Right = FVector(R0);
		Anchor.Up = FVector(FVector3f::CrossProduct(N, R0));
		const float Rotation = FMath::RadiansToDegrees(FMath::Atan2(FVector3f::DotProduct(Projector.Right, FVector3f::CrossProduct(N, R0)), FVector3f::DotProduct(Projector.Right, R0)));
		const FCharacterTattooBuilderLayer Layer = UE::CharacterEditTools::Tattoo::Tests::MakeStampLayer(Anchor, FVector2D(Projector.SizeCm.X, Projector.SizeCm.Y), nullptr, Rotation,
			Projector.SizeCm.Z, 1.0f, ECharacterTattooBuilderStampScope::Skin, Projector.MinFacing);

		FCharacterTattooBuilderProjectedPatch Exact;
		FCharacterTattooBuilderProjectedPatch Inputs;
		if (!FCharacterTattooBuilderStampProjection::Project(*Snapshot, Layer, 200000, true, true, [] { return false; }, Exact, OutError)
			|| !FCharacterTattooBuilderStampProjection::Project(*Snapshot, Layer, 200000, false, false, [] { return false; }, Inputs, OutError))
		{
			return false;
		}
		OutPatches.Reset();
		OutConnected.Reset();
		for (int32 Index = 0; Index < InScene.Receivers.Num(); ++Index)
		{
			const int32 SnapshotIndex = Snapshot->FindSurface(InScene.SurfaceNames[Index]);
			OutPatches.Add(Exact.PerSurface.IsValidIndex(SnapshotIndex) ? Exact.PerSurface[SnapshotIndex] : nullptr);
			OutConnected.Add(Inputs.ConnectedTriangles.IsValidIndex(SnapshotIndex) ? Inputs.ConnectedTriangles[SnapshotIndex] : TArray<int32>());
		}
		OutOccluders = Inputs.Occluders;
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorProjectorVsReferenceTest, "CharacterCreationTools.TattooBuilder.StampCompositor.ProjectorVsReference",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderStampCompositorProjectorVsReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable() || !UE::CharacterEditTools::Shaders::IsTattooStampShadersAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("C7 (projector vs CPU reference)"));
	}
	constexpr int32 Resolution = 1024;
	constexpr int32 DepthResolution = 1024;
	constexpr float DepthBias = 0.002f;
	FArtworks Artworks;
	UTexture2D* Pattern = Artworks.Add(MakePatternPixels(1234, 128), 128);
	// Opaque artwork too: visibility errors then show at full strength.
	TArray<FColor> OpaquePixels = MakePatternPixels(4321, 128);
	for (FColor& Pixel : OpaquePixels)
	{
		Pixel.A = 255;
	}
	UTexture2D* Opaque = Artworks.Add(OpaquePixels, 128);
	FlushRenderingCommands();
	FCharacterTattooBuilderCPUCompositor Cpu(Artworks.Reader);
	FCharacterTattooBuilderGPUCompositor Gpu;

	int32 ReferenceScenes = 0;
	FString ReferenceErrors;
	for (const FProjectorScene& Scene : MakeProjectorScenes())
	{
		// The CPU reference when it accepts the scene, else the analytic clip of the scene (exact for these scenes).
		TArray<TSharedPtr<const FCharacterTattooBuilderStampPatch>> References;
		TArray<TArray<int32>> Connected;
		TSharedPtr<const FCharacterTattooBuilderStampOccluders> Occluders;
		FText ReferenceError;
		const bool bReference = RunCPUReference(Scene, References, Connected, Occluders, ReferenceError);
		if (bReference)
		{
			++ReferenceScenes;
		}
		else
		{
			ReferenceErrors += FString::Printf(TEXT(" [%s: %s]"), *Scene.Name, *ReferenceError.ToString());
			References.Reset();
			Connected.Reset();
			TSharedPtr<FCharacterTattooBuilderStampOccluders> AllOccluders = MakeShared<FCharacterTattooBuilderStampOccluders>();
			AllOccluders->Key = Scene.Name;
			for (const FTestMesh& Mesh : Scene.Receivers)
			{
				References.Add(ClipToProjector(Mesh, Scene.Projector, {}, Scene.Hidden));
				Connected.Add(FindTrianglesInFootprint(Mesh, Scene.Projector));
				Mesh.AppendTrianglePositions(AllOccluders->Positions);
			}
			for (const FTestMesh& Mesh : Scene.Occluders)
			{
				Mesh.AppendTrianglePositions(AllOccluders->Positions);
			}
			Occluders = MoveTemp(AllOccluders);
		}

		for (UTexture2D* Artwork : { Pattern, Opaque })
		{
			const FString Label = FString::Printf(TEXT("%s%s"), *Scene.Name, Artwork == Opaque ? TEXT(" opaque") : TEXT(""));
			TArray<TUniquePtr<FTargets>> Targets;
			FCharacterTattooBuilderCompositeRequest ProjectorRequest;
			FCharacterTattooBuilderCompositeRequest ReferenceRequest;
			ProjectorRequest.Revision = ReferenceRequest.Revision = 500;
			ProjectorRequest.StampDepthResolution = ReferenceRequest.StampDepthResolution = DepthResolution;
			ProjectorRequest.StampDepthBias = ReferenceRequest.StampDepthBias = DepthBias;
			for (int32 Index = 0; Index < Scene.Receivers.Num(); ++Index)
			{
				Targets.Add(MakeUnique<FTargets>(Resolution));
				const TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> Geometry = Scene.Receivers[Index].MakeGeometry(Scene.Name + Scene.SurfaceNames[Index].ToString());
				ProjectorRequest.Surfaces.Add(MakeStampSurface(Scene.SurfaceNames[Index], Resolution, *Targets.Last(), {},
					{ MakeProjectorStamp(Artwork, Scene.Projector, Connected[Index], Occluders, Geometry, 1.0f, 0) }));
				ReferenceRequest.Surfaces.Add(MakeStampSurface(Scene.SurfaceNames[Index], Resolution, *Targets.Last(), {},
					{ MakePatchStamp(Artwork, References[Index] ? References[Index] : MakeShared<FCharacterTattooBuilderStampPatch>(), 1.0f, Scene.Projector.MinFacing, 0) }));
			}
			// Reference raster (CPU patch), CPU projector mode (+ occlusion-edge mask), GPU projector mode.
			TArray<TArray<FLinearColor>> RefColor;
			TArray<TArray<FLinearColor>> RefAlpha;
			TArray<TArray<FLinearColor>> GpuColor;
			TArray<TArray<FLinearColor>> GpuAlpha;
			const FCharacterTattooBuilderCompositeRequest ProjectorCopy = ProjectorRequest;
			if (!TestTrue(TEXT("Reference composite"), CompositeAndRead(Cpu, MoveTemp(ReferenceRequest), RefColor, RefAlpha))
				|| !TestTrue(TEXT("GPU projector composite"), CompositeAndRead(Gpu, MoveTemp(ProjectorRequest), GpuColor, GpuAlpha)))
			{
				return false;
			}
			for (int32 Index = 0; Index < Scene.Receivers.Num(); ++Index)
			{
				UE::CharacterEditTools::Tattoo::CPU::FMaps CpuMaps;
				FCharacterTattooBuilderCPUCompositor::FSurfaceDiagnostics Diagnostics;
				Diagnostics.EdgeTexels = 2;
				Cpu.CompositeSurface(ProjectorCopy.Surfaces[Index], CpuMaps, nullptr, 0, &Diagnostics, DepthResolution, DepthBias);
				const TArray<FLinearColor> Reference = CombineColorAlpha(RefColor[Index], RefAlpha[Index]);
				const TArray<FLinearColor> GpuMap = CombineColorAlpha(GpuColor[Index], GpuAlpha[Index]);
				const TArray<FLinearColor> CpuMap = CombineColorAlpha(CpuMaps.Color, CpuMaps.Alpha);
				int64 Covered = 0;
				int64 EdgePixels = 0;
				for (int32 Pixel = 0; Pixel < Reference.Num(); ++Pixel)
				{
					Covered += Reference[Pixel].A > 0.0f ? 1 : 0;
					EdgePixels += Diagnostics.EdgeMask.IsValidIndex(Pixel) && Diagnostics.EdgeMask[Pixel] ? 1 : 0;
				}
				const FString SurfaceLabel = FString::Printf(TEXT("%s %s"), *Label, *Scene.SurfaceNames[Index].ToString());
				if (Artwork == Opaque)
				{
					SaveMapPng(FString::Printf(TEXT("TattooStamp_Projector_%s_%s_GPU"), *Scene.Name.Replace(TEXT(" "), TEXT("_")), *Scene.SurfaceNames[Index].ToString()),
						GpuColor[Index], GpuAlpha[Index], Resolution);
				}
				AddInfo(FString::Printf(TEXT("%s: reference %s, %d patch triangles, %d connected triangles, covered %.2f %%, occlusion-edge pixels (<= 2 depth texels) %lld"),
					*SurfaceLabel, bReference ? TEXT("S3-E CPU reference") : TEXT("analytic clip"), References[Index] ? References[Index]->TargetUVs.Num() / 3 : 0, Connected[Index].Num(),
					100.0 * Covered / Reference.Num(), EdgePixels));
				TestTrue(FString::Printf(TEXT("%s: the reference covers pixels"), *SurfaceLabel), Covered > 0);
				ReportDiff(*this, FString::Printf(TEXT("ProjectorVsReference %s"), *SurfaceLabel), CompareImagesExcluding(Reference, GpuMap, WithinDiff, Diagnostics.EdgeMask),
					ReferenceMeanLimit, ReferenceWithinLimit, Reference, GpuMap, Resolution);
				ReportDiff(*this, FString::Printf(TEXT("Projector CPU vs GPU %s"), *SurfaceLabel), CompareImages(CpuMap, GpuMap, WithinDiff),
					CpuVsGpuMeanLimit, CpuVsGpuWithinLimit, CpuMap, GpuMap, Resolution);
			}
		}
	}
	if (ReferenceScenes == 0)
	{
		AddWarning(FString::Printf(TEXT("needs S3-E: the CPU reference is not available, the synthetic scenes were checked against their analytic clip instead:%s"), *ReferenceErrors));
	}
	AddInfo(TEXT("The real stamps of C4 (f_med + face surface data) are checked by StampCompositor.ProjectorVsReferenceReal."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorResolutionTest, "CharacterCreationTools.TattooBuilder.StampCompositor.ResolutionMismatch",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderStampCompositorResolutionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	// A 512 composite (InteractiveResolution) into the tool's 1K targets fills the whole target on both backends, alike.
	FArtworks Artworks;
	UTexture2D* Pattern = Artworks.Add(MakePatternPixels(55, 64), 64);
	FlushRenderingCommands();
	const TArray<TSharedRef<ICharacterTattooBuilderCompositor>> Backends = MakeBackends(*this, Artworks);
	constexpr int32 Composite = 512;
	constexpr int32 Target = 1024;
	const FTestMesh Sheet = MakeFlatMesh(FVector2f(-10.0f, -10.0f), FVector2f(10.0f, 10.0f), 0.0f, 4, FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = MakeIdentityTransfer(Sheet, TEXT("ResolutionMismatch"));
	TArray<TArray<FLinearColor>> Results;
	for (const TSharedRef<ICharacterTattooBuilderCompositor>& Backend : Backends)
	{
		const FString Name = UEnum::GetValueAsString(Backend->GetBackend());
		FTargets Targets(Target);
		FCharacterTattooBuilderCompositeRequest Request;
		Request.Revision = 600;
		const FCharacterTattooBuilderCompositeLayer Layer = MakeCompositeLayer(Pattern, 1.0f, FVector2f(0.5f, 0.5f), FVector2f(0.9f, 0.9f));
		Request.Surfaces.Add(MakeStampSurface(TEXT("Body"), Composite, Targets, { Layer }, {}, Transfer, 2));
		if (Backend->GetBackend() == ECharacterTattooBuilderBackend::CPU)
		{
			// The upload path (Submit) of the CPU backend, as the tool uses it.
			FCharacterTattooBuilderCompositeStats Stats;
			TestTrue(TEXT("CPU submit completes"), SubmitAndWait(*Backend, MoveTemp(Request), &Stats));
			TestTrue(TEXT("CPU reports success"), Stats.bSucceeded);
			TArray<FLinearColor> Color;
			TArray<FLinearColor> Alpha;
			TestTrue(TEXT("CPU targets read back"), ReadTarget(Targets.Color.Get(), Color) && ReadTarget(Targets.Alpha.Get(), Alpha));
			Results.Add(CombineColorAlpha(Color, Alpha));
		}
		else
		{
			TArray<TArray<FLinearColor>> Color;
			TArray<TArray<FLinearColor>> Alpha;
			TestTrue(TEXT("GPU composites"), CompositeAndRead(*Backend, MoveTemp(Request), Color, Alpha));
			Results.Add(Color.IsEmpty() ? TArray<FLinearColor>() : CombineColorAlpha(Color[0], Alpha[0]));
		}
		const TArray<FLinearColor>& Pixels = Results.Last();
		if (Pixels.Num() != Target * Target)
		{
			AddError(FString::Printf(TEXT("%s: the target was not read back at %d px"), *Name, Target));
			continue;
		}
		// The layer spans 5 %..95 % of the atlas: every quadrant of the target must hold coverage (not only the top-left one).
		int64 Quadrants[4] = { 0, 0, 0, 0 };
		for (int32 Y = 0; Y < Target; ++Y)
		{
			for (int32 X = 0; X < Target; ++X)
			{
				Quadrants[(Y >= Target / 2 ? 2 : 0) + (X >= Target / 2 ? 1 : 0)] += Pixels[Y * Target + X].A > 0.0f ? 1 : 0;
			}
		}
		AddInfo(FString::Printf(TEXT("%s %d -> %d: covered pixels per quadrant %lld %lld %lld %lld"), *Name, Composite, Target, Quadrants[0], Quadrants[1], Quadrants[2], Quadrants[3]));
		TestTrue(FString::Printf(TEXT("%s fills the whole target"), *Name), Quadrants[0] > 0 && Quadrants[1] > 0 && Quadrants[2] > 0 && Quadrants[3] > 0);
	}
	if (Results.Num() == 2 && Results[0].Num() == Results[1].Num())
	{
		ReportDiff(*this, TEXT("ResolutionMismatch CPU vs GPU"), CompareImages(Results[0], Results[1], WithinDiff), CpuVsGpuMeanLimit, CpuVsGpuWithinLimit, Results[0], Results[1], Target);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStampCompositorCacheBoundsTest, "CharacterCreationTools.TattooBuilder.StampCompositor.CacheBounds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderStampCompositorCacheBoundsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::StampCompositorTests;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("review A5 (cache bounds)"));
	}
	// 2K edits, a 4K GenerateOutputs, more 2K edits: the 4K pixel-id maps don't stay pinned after a few submits, and no
	// transfer data ever keeps more than 2 resolutions.
	FArtworks Artworks;
	UTexture2D* Red = Artworks.AddSolid(FColor::Red);
	FlushRenderingCommands();
	const FTestMesh Sheet = MakeFlatMesh(FVector2f(-10.0f, -10.0f), FVector2f(10.0f, 10.0f), 0.0f, 4, FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = MakeIdentityTransfer(Sheet, TEXT("CacheBounds"));
	FCharacterTattooBuilderGPUCompositor Gpu;
	int64 Revision = 700;
	auto Submit = [&](int32 InResolution)
	{
		FTargets Targets(InResolution);
		FCharacterTattooBuilderCompositeRequest Request;
		Request.Revision = ++Revision;
		Request.Surfaces.Add(MakeStampSurface(TEXT("Body"), InResolution, Targets, { MakeCompositeLayer(Red, 1.0f) }, {}, Transfer, 2));
		SubmitAndWait(Gpu, MoveTemp(Request));
	};
	Submit(512);
	Submit(1024);
	Submit(2048);
	Submit(4096);
	FCharacterTattooBuilderGPUCompositor::FCacheStats Stats = Gpu.GetCacheStats();
	AddInfo(FString::Printf(TEXT("After 512, 1K, 2K, 4K: %d coverage maps over %d resolutions"), Stats.CoverageMaps, Stats.MaxResolutionsPerObject));
	TestTrue(TEXT("At most 2 resolutions per transfer data"), Stats.MaxResolutionsPerObject <= 2);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Submit(512);
	}
	Stats = Gpu.GetCacheStats();
	AddInfo(FString::Printf(TEXT("After 20 more 512 submits: %d coverage maps, largest cached resolution %d"), Stats.CoverageMaps, Stats.LargestResolution));
	TestTrue(TEXT("Idle large coverage maps are released"), Stats.LargestResolution <= 512);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
