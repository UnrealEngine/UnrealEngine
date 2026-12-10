// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderCompositorInternalsTestUtils.h"
#include "CharacterTattooBuilderTestGates.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderToolTestHooks.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"

/**
 * GPU compositor internals:
 * - Compositor.DirtyRectMatchesFull: after every edit of a sequence, the dirty-rect update equals a full recomposite (fp16 regrouping
 *   tolerance), and an unchanged request renders nothing.
 * - Compositor.FusedResolveMatches: the fused final pad + resolve gives the same maps as separate gather and resolve passes.
 * - Compositor.BakeLeavesNoCoverage: a bake request with bCacheCoverage false leaves no coverage maps of its size (direct, and through
 *   the tool's GenerateOutputs).
 * - Compositor.TargetGenerationInvalidatesHistory: targets written outside the compositor (a clear) and announced by a new
 *   TargetGeneration are recomposited in full.
 */
namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests
{
	/** Submits one surface and waits. */
	static bool SubmitSurface(FCharacterTattooBuilderGPUCompositor& InGpu, int64& InOutRevision, FCharacterTattooBuilderSurfaceRequest&& InSurface,
		bool bInCacheCoverage = true, bool bInKeepTargetHistory = true)
	{
		FCharacterTattooBuilderCompositeRequest Request;
		Request.Revision = InOutRevision++;
		Request.bCacheCoverage = bInCacheCoverage;
		Request.bKeepTargetHistory = bInKeepTargetHistory;
		Request.Surfaces.Add(MoveTemp(InSurface));
		return SubmitAndWait(InGpu, MoveTemp(Request));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorDirtyRectMatchesFullTest, "CharacterCreationTools.TattooBuilder.Compositor.DirtyRectMatchesFull",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderCompositorDirtyRectMatchesFullTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests;
	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("Compositor.DirtyRectMatchesFull"));
	}
	const FScopedCompositorCVars CVars;
	constexpr int32 Resolution = 2048;
	// One fp16 step of regrouped accumulate batches (measured 1/1024), with margin.
	constexpr float Tolerance = 2e-3f;
	const TArray<TStrongObjectPtr<UTexture2D>> Artworks = MakeArtworks();
	const TArray<FEdit> Edits = MakeEditSequence(Artworks);
	int64 Revision = 1;
	int64 DirtyUpdates = 0;
	for (const FSurfaceCase& Surface : MakeSurfaceCases())
	{
		CVars.Set(/*DirtyRect*/ 1, /*Fuse*/ 1);
		FTargets Targets(Resolution);
		FTargets RefTargets(Resolution);
		FCharacterTattooBuilderGPUCompositor Gpu;
		TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeSeededLayers(Artworks, 12);
		SubmitSurface(Gpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Targets));
		for (const FEdit& Edit : Edits)
		{
			Edit.Apply(Layers);
			const FCharacterTattooBuilderGPUCompositor::FCacheStats Before = Gpu.GetCacheStats();
			TestTrue(FString::Printf(TEXT("%s %s: rendered"), *Surface.Name, Edit.Name), SubmitSurface(Gpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Targets)));
			const FCharacterTattooBuilderGPUCompositor::FCacheStats After = Gpu.GetCacheStats();
			const int64 Dirty = After.DirtySurfaces - Before.DirtySurfaces;
			const int64 Skipped = After.SkippedSurfaces - Before.SkippedSurfaces;
			const int64 Full = After.FullSurfaces - Before.FullSurfaces;
			DirtyUpdates += Dirty;

			// Reference: a fresh compositor (no history) with the dirty path off.
			CVars.Set(/*DirtyRect*/ 0, /*Fuse*/ 1);
			{
				FCharacterTattooBuilderGPUCompositor RefGpu;
				SubmitSurface(RefGpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, RefTargets));
			}
			CVars.Set(/*DirtyRect*/ 1, /*Fuse*/ 1);
			const FPixelDiff Diff = CompareTargets(Targets, RefTargets);
			AddInfo(FString::Printf(TEXT("%s %s: max |diff| %g (%lld px > 1e-3), dirty %lld, skipped %lld, full %lld"), *Surface.Name, Edit.Name, Diff.MaxAbs, Diff.Over, Dirty,
				Skipped, Full));
			TestTrue(FString::Printf(TEXT("%s %s: max |diff| vs a full recomposite %g <= %g"), *Surface.Name, Edit.Name, Diff.MaxAbs, Tolerance), Diff.MaxAbs <= Tolerance);
			TestEqual(FString::Printf(TEXT("%s %s: one surface update"), *Surface.Name, Edit.Name), Dirty + Skipped + Full, int64(1));
			if (FCString::Strcmp(Edit.Name, TEXT("noop")) == 0)
			{
				TestEqual(FString::Printf(TEXT("%s: an unchanged request renders nothing"), *Surface.Name), Skipped, int64(1));
			}
			else
			{
				TestEqual(FString::Printf(TEXT("%s %s: a change is rendered"), *Surface.Name, Edit.Name), Skipped, int64(0));
			}
		}
	}
	// Face edits have small rects: at least those must take the dirty path, or the test would not exercise it.
	TestTrue(FString::Printf(TEXT("The dirty path ran (%lld updates)"), DirtyUpdates), DirtyUpdates >= 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorFusedResolveMatchesTest, "CharacterCreationTools.TattooBuilder.Compositor.FusedResolveMatches",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderCompositorFusedResolveMatchesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests;
	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("Compositor.FusedResolveMatches"));
	}
	const FScopedCompositorCVars CVars;
	constexpr int32 Resolution = 2048;
	const TArray<TStrongObjectPtr<UTexture2D>> Artworks = MakeArtworks();
	const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeSeededLayers(Artworks, 10);
	TArray<FSurfaceCase> Surfaces;
	Surfaces.Add({ TEXT("FaceMask"), nullptr, MakeHoleyMask() });
	Surfaces.Add({ TEXT("Body"), MakeBodyLikeTransfer(), nullptr });
	// Transfer then mask: the target pad stays separate, the mask pad resolves.
	Surfaces.Add({ TEXT("BodyMask"), Surfaces[1].Transfer, Surfaces[0].Mask });
	int64 Revision = 1;
	for (const FSurfaceCase& Surface : Surfaces)
	{
		FTargets Fused(Resolution);
		FTargets Separate(Resolution);
		for (const int32 Fuse : { 1, 0 })
		{
			CVars.Set(/*DirtyRect*/ 0, Fuse);
			FCharacterTattooBuilderGPUCompositor Gpu;
			TestTrue(FString::Printf(TEXT("%s fuse %d: rendered"), *Surface.Name, Fuse), SubmitSurface(Gpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Fuse ? Fused : Separate)));
		}
		const FPixelDiff Diff = CompareTargets(Fused, Separate, 1e-6f);
		AddInfo(FString::Printf(TEXT("%s: fused vs separate max |diff| %g"), *Surface.Name, Diff.MaxAbs));
		TestTrue(FString::Printf(TEXT("%s: fused vs separate max |diff| %g <= 1e-6"), *Surface.Name, Diff.MaxAbs), Diff.MaxAbs <= 1e-6f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorBakeLeavesNoCoverageTest, "CharacterCreationTools.TattooBuilder.Compositor.BakeLeavesNoCoverage",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderCompositorBakeLeavesNoCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests;
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return SkipOrFailWithoutTattooGPU(*this, TEXT("Compositor.BakeLeavesNoCoverage"));
	}
	const FScopedCompositorCVars CVars;
	CVars.Set(/*DirtyRect*/ 1, /*Fuse*/ 1);

	// Direct: a 2K live update, then a 4K bake request that does not cache coverage.
	{
		const TArray<TStrongObjectPtr<UTexture2D>> Artworks = MakeArtworks();
		const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeSeededLayers(Artworks, 10);
		const FSurfaceCase Body{ TEXT("Body"), MakeBodyLikeTransfer(), nullptr };
		FCharacterTattooBuilderGPUCompositor Gpu;
		FTargets Live(2048);
		int64 Revision = 1;
		SubmitSurface(Gpu, Revision, MakeCaseSurface(Body, 2048, Layers, Live));
		const FCharacterTattooBuilderGPUCompositor::FCacheStats AfterLive = Gpu.GetCacheStats();
		{
			FTargets Bake(4096);
			TestTrue(TEXT("4K bake rendered"), SubmitSurface(Gpu, Revision, MakeCaseSurface(Body, 4096, Layers, Bake), /*bInCacheCoverage*/ false, /*bInKeepTargetHistory*/ false));
			const FCharacterTattooBuilderGPUCompositor::FCacheStats AfterBake = Gpu.GetCacheStats();
			AddInfo(FString::Printf(TEXT("Coverage maps: %d after the live update (largest %d), %d after the 4K bake (largest %d); histories %d -> %d"), AfterLive.CoverageMaps,
				AfterLive.LargestResolution, AfterBake.CoverageMaps, AfterBake.LargestResolution, AfterLive.Histories, AfterBake.Histories));
			TestEqual(TEXT("Largest cached coverage after the bake"), AfterBake.LargestResolution, 2048);
			TestEqual(TEXT("Coverage maps after the bake (source + target at 2K)"), AfterBake.CoverageMaps, 2);
			TestEqual(TEXT("The bake targets get no dirty-rect history"), AfterBake.Histories, AfterLive.Histories);
			Bake.Color->ReleaseResource();
			Bake.Alpha->ReleaseResource();
		}
		// Live editing goes on with the cached 2K maps.
		TArray<FCharacterTattooBuilderCompositeLayer> Moved = Layers;
		Moved[0].Center.X += 0.01f;
		TestTrue(TEXT("A live edit after the bake renders"), SubmitSurface(Gpu, Revision, MakeCaseSurface(Body, 2048, Moved, Live)));
		TestEqual(TEXT("Coverage maps after more live edits"), Gpu.GetCacheStats().CoverageMaps, 2);
	}

	// Through the tool: GenerateOutputs at the live size caches (bCacheCoverage), at another size it leaves nothing of that size.
	{
		constexpr int32 LiveResolution = 256;
		const FName BodyId = TEXT("m_med");
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> BodyData(MakeQuadSurfaceData({}, TEXT("quads-m_med"), BodyId));
		TStrongObjectPtr<UTexture2D> Red(MakeSolidTexture(FColor::Red));
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfigWithBodies({ { BodyId, BodyData.Get() } }));
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = UE::CharacterEditTools::Tattoo::MakeResolution(LiveResolution);
		}
		Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::GPU;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = Config.Get();
		Params.InitialState.Layers = { MakeLayer(BodySurface, FVector2D(0.3, 0.5), FVector2D(0.2, 0.2), 0.f, Red.Get(), 1.f, true, TEXT("Arm")) };
		Params.BodyId = BodyId;
		Params.ToolName = TEXT("TattooBuilderBakeCoverage");
		Tool->Initialize(Params);
		Tool->WaitForIdle(60.f);

		struct FObserved
		{
			bool bCalled = false;
			bool bCacheCoverage = false;
			bool bKeepTargetHistory = true;
			FCharacterTattooBuilderGPUCompositor::FCacheStats Stats;
		};
		FObserved Observed;
		UE::CharacterEditTools::Tattoo::ToolTestHooks::FObserver Observer;
		Observer.OnGenerateOutputs = [&Observed](TNotNull<const UCharacterEditTattooBuilderTool*>, const FCharacterTattooBuilderCompositeRequest& InRequest,
			ICharacterTattooBuilderCompositor& InCompositor)
		{
			Observed.bCalled = true;
			Observed.bCacheCoverage = InRequest.bCacheCoverage;
			Observed.bKeepTargetHistory = InRequest.bKeepTargetHistory;
			if (InCompositor.GetBackend() == ECharacterTattooBuilderBackend::GPU)
			{
				Observed.Stats = static_cast<FCharacterTattooBuilderGPUCompositor&>(InCompositor).GetCacheStats();
			}
		};
		const UE::CharacterEditTools::Tattoo::ToolTestHooks::FScopedObserver ScopedObserver(Observer);
		FText Error;
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		TestTrue(FString::Printf(TEXT("GenerateOutputs at the live size (%s)"), *Error.ToString()), Tool->GenerateOutputs(LiveResolution, nullptr, Outputs, Error));
		const FObserved AtLive = Observed;
		Observed = FObserved();
		TestTrue(FString::Printf(TEXT("GenerateOutputs at twice the live size (%s)"), *Error.ToString()), Tool->GenerateOutputs(LiveResolution * 2, nullptr, Outputs, Error));
		const FObserved AtBake = Observed;
		if (TestTrue(TEXT("The GenerateOutputs hook ran (GPU backend)"), AtLive.bCalled && AtBake.bCalled))
		{
			AddInfo(FString::Printf(TEXT("Tool: coverage maps %d (largest %d) after a bake at %d, %d (largest %d) after a bake at %d"), AtLive.Stats.CoverageMaps,
				AtLive.Stats.LargestResolution, LiveResolution, AtBake.Stats.CoverageMaps, AtBake.Stats.LargestResolution, LiveResolution * 2));
			TestTrue(TEXT("A bake at the live size caches coverage"), AtLive.bCacheCoverage);
			TestFalse(TEXT("A bake at another size does not cache coverage"), AtBake.bCacheCoverage);
			TestFalse(TEXT("Bake targets keep no history"), AtBake.bKeepTargetHistory);
			TestTrue(TEXT("The live Body surface has coverage maps"), AtLive.Stats.CoverageMaps >= 2);
			TestEqual(TEXT("Largest cached coverage after a bake at another size"), AtBake.Stats.LargestResolution, LiveResolution);
			TestEqual(TEXT("Coverage maps after a bake at another size"), AtBake.Stats.CoverageMaps, AtLive.Stats.CoverageMaps);
			TestEqual(TEXT("Histories after the bakes (live targets only)"), AtBake.Stats.Histories, AtLive.Stats.Histories);
		}
		Tool->Shutdown();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorTargetGenerationTest, "CharacterCreationTools.TattooBuilder.Compositor.TargetGenerationInvalidatesHistory",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderCompositorTargetGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests;
	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("Compositor.TargetGenerationInvalidatesHistory"));
	}
	const FScopedCompositorCVars CVars;
	CVars.Set(/*DirtyRect*/ 1, /*Fuse*/ 1);
	constexpr int32 Resolution = 2048;
	const TArray<TStrongObjectPtr<UTexture2D>> Artworks = MakeArtworks();
	const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeSeededLayers(Artworks, 10);
	int64 Revision = 1;
	TArray<FSurfaceCase> Surfaces;
	Surfaces.Add({ TEXT("Face"), nullptr, nullptr });
	Surfaces.Add({ TEXT("Body"), MakeBodyLikeTransfer(), nullptr });
	for (const FSurfaceCase& Surface : Surfaces)
	{
		FTargets Reference(Resolution);
		{
			FCharacterTattooBuilderGPUCompositor RefGpu;
			SubmitSurface(RefGpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Reference));
		}
		FTargets Targets(Resolution);
		FCharacterTattooBuilderGPUCompositor Gpu;
		SubmitSurface(Gpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Targets, /*TargetGeneration*/ 0));
		auto ClearTargets = [&Targets]()
		{
			Targets.Color->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
			Targets.Alpha->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
			FlushRenderingCommands();
		};

		// The mechanism under test: with the same generation the compositor trusts its history and renders nothing.
		ClearTargets();
		FCharacterTattooBuilderGPUCompositor::FCacheStats Before = Gpu.GetCacheStats();
		SubmitSurface(Gpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Targets, /*TargetGeneration*/ 0));
		FCharacterTattooBuilderGPUCompositor::FCacheStats After = Gpu.GetCacheStats();
		TestEqual(FString::Printf(TEXT("%s: an unchanged request with the same generation is skipped"), *Surface.Name), After.SkippedSurfaces - Before.SkippedSurfaces, int64(1));

		// A new generation after the outside write: full recomposite, equal to the reference (not a black target).
		ClearTargets();
		Before = Gpu.GetCacheStats();
		TestTrue(FString::Printf(TEXT("%s: new generation renders after the clear"), *Surface.Name),
			SubmitSurface(Gpu, Revision, MakeCaseSurface(Surface, Resolution, Layers, Targets, /*TargetGeneration*/ 1)));
		After = Gpu.GetCacheStats();
		TestEqual(FString::Printf(TEXT("%s: a new generation recomposites in full"), *Surface.Name), After.FullSurfaces - Before.FullSurfaces, int64(1));
		const FPixelDiff Diff = CompareTargets(Targets, Reference, 1e-6f);
		TArray<FLinearColor> ReferenceCoverage;
		int64 CoveredTexels = 0;
		if (TestTrue(FString::Printf(TEXT("%s: reference coverage reads back"), *Surface.Name), ReadTarget(Reference.Alpha.Get(), ReferenceCoverage)))
		{
			for (const FLinearColor& Pixel : ReferenceCoverage)
			{
				CoveredTexels += Pixel.R > 0.0f ? 1 : 0;
			}
		}
		TestTrue(FString::Printf(TEXT("%s: full recomposite reference contains tattoo coverage (%lld texels)"), *Surface.Name, CoveredTexels), CoveredTexels > 0);
		AddInfo(FString::Printf(TEXT("%s: after the clear and a new generation, max |diff| vs a full recomposite %g"), *Surface.Name, Diff.MaxAbs));
		TestTrue(FString::Printf(TEXT("%s: equals a full recomposite (max |diff| %g)"), *Surface.Name, Diff.MaxAbs), Diff.MaxAbs <= 1e-6f);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
