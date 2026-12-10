// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "Engine/Texture2D.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

/**
 * UCharacterEditTattooBuilderTool::GenerateOutputsForState / ValidateStateForAssembly (Assembly without a live tool).
 * - the maps equal a live tool's GenerateOutputs for the same state, on the CPU and the GPU backend (UV layers on both surfaces and a
 *   stamp across the neck seam);
 * - the refusals use the live tool's ValidateForAssembly texts (unsupported body, missing artwork, ambiguous overlap, unresolved
 *   anchor) plus the request's own checks (config, backend, surface);
 * - a live tool is untouched (its outputs, revisions and state are unchanged), the transient tool is gone;
 * - the render targets are outered to Request.Outer and always RF_Transient (their pixels are never serialized);
 * - CPU vs GPU time of the offline generation per resolution, logged.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::OfflineOutputTests
{
	const FName MMed = TEXT("m_med");
	const FName FMed = TEXT("f_med");
	/** Face triangle 16 corner 0 is (-10, 0, 0): on the neck seam (the Tool.Stamps fixture). */
	constexpr int32 SeamTriangle = 16;
	/** An interior Body triangle (cell 1, 1 of the m_med grid): its anchor does not resolve on the f_med topology. */
	constexpr int32 BodyTriangle = 10;
	constexpr int32 TestResolution = 256;

	void Offset(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData, const FVector3f& InOffset)
	{
		for (FVector3f& Position : InOutData->Positions)
		{
			Position += InOffset;
		}
		FinalizeTestGeometry(InOutData);
	}

	void AddTransfer(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData)
	{
		const UCharacterTattooBuilderSurfaceData* Quads = MakeQuadSurfaceData({}, InOutData->Revision);
		InOutData->TransferSourceUVs = Quads->TransferSourceUVs;
		InOutData->TransferTargetUVs = Quads->TransferTargetUVs;
		InOutData->AuthoringTriangleUVs = Quads->AuthoringTriangleUVs;
		InOutData->LayoutRevision = InOutData->MappingRevision = InOutData->Revision;
	}

	/** Face grid (Native) + Body m_med grid with the transfer quads meeting it at x = -10 (neck seam); f_med is another topology. */
	struct FFixture
	{
		TStrongObjectPtr<UTexture2D> Art;
		TStrongObjectPtr<UTexture2D> Blue;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Face;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Body;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> OtherBody;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;

		FFixture()
		{
			Art.Reset(MakeSolidTexture(FColor::Red, 8));
			Blue.Reset(MakeSolidTexture(FColor(20, 60, 220, 200), 8));
			Face.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("offline-face-grid")));
			Body.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("offline-body-grid")));
			Offset(Body.Get(), FVector3f(-20.f, 0.f, 0.f));
			AddTransfer(Body.Get());
			OtherBody.Reset(MakeGridSurfaceData(2, 2, 10.f, false, TEXT("offline-other-body")));
			Offset(OtherBody.Get(), FVector3f(-20.f, 0.f, 0.f));
			AddTransfer(OtherBody.Get());
			Config.Reset(MakeTestConfigWithBodies({ { MMed, Body.Get() }, { FMed, OtherBody.Get() } }, Art.Get(), Face.Get()));
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = UE::CharacterEditTools::Tattoo::MakeResolution(TestResolution);
			}
		}

		TStrongObjectPtr<UCharacterEditTattooBuilderTool> MakeTool(const FCharacterTattooBuilderState& InState, FName InBody, ECharacterTattooBuilderBackend InBackend, const TCHAR* InName) const
		{
			TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
			FCharacterTattooBuilderToolInitParams Params;
			Params.Config = Config.Get();
			Params.InitialState = InState;
			Params.BodyId = InBody;
			Params.ToolName = InName;
			Tool->Initialize(Params);
			FText Error;
			Tool->SetCompositorBackend(InBackend, Error);
			Tool->WaitForIdle(60.f);
			return Tool;
		}

		FCharacterTattooBuilderOfflineRequest MakeRequest(const FCharacterTattooBuilderState& InState, FName InBody, ECharacterTattooBuilderBackend InBackend) const
		{
			FCharacterTattooBuilderOfflineRequest Request;
			Request.Config = Config.Get();
			Request.State = InState;
			Request.BodyId = InBody;
			Request.Resolution = TestResolution;
			Request.CompositorBackend = InBackend;
			return Request;
		}
	};

	bool ReadF16(UTextureRenderTarget2D* InTarget, TArray<FFloat16Color>& OutPixels)
	{
		FTextureRenderTargetResource* Resource = InTarget ? InTarget->GameThread_GetRenderTargetResource() : nullptr;
		OutPixels.Reset();
		return Resource && UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputFloat16(Resource, OutPixels) && OutPixels.Num() == int32(InTarget->SizeX * InTarget->SizeY);
	}

	/** Mean and max absolute difference over RGBA, and the number of covered texels (A > 0) of InA. */
	struct FDiff
	{
		double Mean = 0.0;
		float Max = 0.f;
		int64 CoveredA = 0;
		int64 CoveredB = 0;
	};

	FDiff Compare(const TArray<FFloat16Color>& InA, const TArray<FFloat16Color>& InB)
	{
		FDiff Diff;
		double Sum = 0.0;
		for (int32 Index = 0; Index < FMath::Min(InA.Num(), InB.Num()); ++Index)
		{
			const FLinearColor A = InA[Index].GetFloats();
			const FLinearColor B = InB[Index].GetFloats();
			for (const float Delta : { A.R - B.R, A.G - B.G, A.B - B.B, A.A - B.A })
			{
				Sum += FMath::Abs(Delta);
				Diff.Max = FMath::Max(Diff.Max, FMath::Abs(Delta));
			}
			Diff.CoveredA += A.A > 0.f ? 1 : 0;
			Diff.CoveredB += B.A > 0.f ? 1 : 0;
		}
		Diff.Mean = InA.IsEmpty() ? 0.0 : Sum / (4.0 * InA.Num());
		return Diff;
	}

	const FCharacterTattooBuilderSurfaceOutput* FindOutput(const TArray<FCharacterTattooBuilderSurfaceOutput>& InOutputs, FName InSurface)
	{
		return InOutputs.FindByPredicate([InSurface](const FCharacterTattooBuilderSurfaceOutput& InOutput) { return InOutput.Surface == InSurface; });
	}

	/** Live tool objects after a garbage collection (a shut-down transient tool is unreachable and goes away). */
	int32 CountTools()
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		int32 Count = 0;
		for (TObjectIterator<UCharacterEditTattooBuilderTool> It; It; ++It)
		{
			Count += IsValid(*It) ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderOutputOfflineTest, "CharacterCreationTools.TattooBuilder.Output.Offline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderOutputOfflineTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::OfflineOutputTests;

	FFixture Fixture;
	FText Error;

	// The recipe: a Face UV layer, a Body UV layer and a stamp across the neck seam (anchored with a live tool, as a user would).
	FCharacterTattooBuilderState State;
	FCharacterTattooBuilderSurfaceAnchor BodyAnchor;
	{
		const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Anchoring = Fixture.MakeTool(FCharacterTattooBuilderState(), MMed, ECharacterTattooBuilderBackend::CPU, TEXT("TattooBuilderAnchoring"));
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		if (!TestTrue(FString::Printf(TEXT("MakeAnchorFromSurfacePoint (%s)"), *Error.ToString()),
			Anchoring->MakeAnchorFromSurfacePoint(FaceSurface, SeamTriangle, FVector(1.0, 0.0, 0.0), Anchor, Error)
			&& Anchoring->MakeAnchorFromSurfacePoint(BodySurface, BodyTriangle, FVector(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0), BodyAnchor, Error)))
		{
			Anchoring->Shutdown();
			return false;
		}
		Anchoring->Shutdown();
		State.Layers.Add(MakeLayer(FaceSurface, FVector2D(0.4, 0.5), FVector2D(0.3, 0.2), 20.f, Fixture.Art.Get(), 1.f, true, TEXT("Cheek")));
		State.Layers.Add(MakeLayer(BodySurface, FVector2D(0.3, 0.5), FVector2D(0.15, 0.2), 0.f, Fixture.Blue.Get(), 0.8f, true, TEXT("Arm")));
		State.Layers.Add(MakeStampLayer(Anchor, FVector2D(8.0, 10.0), Fixture.Art.Get(), 15.f, 3.f));
	}

	// Validation passes on the supported body.
	FText Reason;
	TestTrue(FString::Printf(TEXT("ValidateStateForAssembly on m_med (%s)"), *Reason.ToString()),
		UCharacterEditTattooBuilderTool::ValidateStateForAssembly(Fixture.MakeRequest(State, MMed, ECharacterTattooBuilderBackend::CPU), Reason));

	// Equality with a live tool's GenerateOutputs, per backend. The live tool is untouched by the offline call.
	const bool bCanRender = FApp::CanEverRender();
	TArray<ECharacterTattooBuilderBackend> Backends = { ECharacterTattooBuilderBackend::CPU };
	if (FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		Backends.Add(ECharacterTattooBuilderBackend::GPU);
	}
	else
	{
		AddInfo(TEXT("The GPU compositor is not available on this RHI: only the CPU backend is compared."));
	}
	for (const ECharacterTattooBuilderBackend Backend : Backends)
	{
		// Counted with a garbage collection, so only here and at the end of the iteration (no unrooted outputs alive).
		const int32 ToolsBefore = CountTools();
		const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Live = Fixture.MakeTool(State, MMed, Backend, TEXT("TattooBuilderLive"));
		TArray<FCharacterTattooBuilderSurfaceOutput> LiveOutputs;
		if (!TestTrue(FString::Printf(TEXT("%s: live GenerateOutputs (%s)"), *UEnum::GetValueAsString(Backend), *Error.ToString()), Live->GenerateOutputs(TestResolution, nullptr, LiveOutputs, Error)))
		{
			Live->Shutdown();
			return false;
		}

		const TArray<FCharacterTattooBuilderSurfaceOutput> LiveRealtimeBefore = Live->GetOutputs();
		const FCharacterTattooBuilderState LiveStateBefore = Live->GetState();

		const TStrongObjectPtr<UPackage> Outer(NewObject<UPackage>(nullptr, *FString::Printf(TEXT("/Temp/TattooOfflineOutputs_%s"), *FGuid::NewGuid().ToString()), RF_Transient));
		FCharacterTattooBuilderOfflineRequest Request = Fixture.MakeRequest(State, MMed, Backend);
		Request.Outer = Outer.Get();
		TArray<FCharacterTattooBuilderSurfaceOutput> Offline;
		const double StartSeconds = FPlatformTime::Seconds();
		const bool bGenerated = UCharacterEditTattooBuilderTool::GenerateOutputsForState(Request, Offline, Error);
		const double Seconds = FPlatformTime::Seconds() - StartSeconds;
		if (!TestTrue(FString::Printf(TEXT("%s: GenerateOutputsForState (%s)"), *UEnum::GetValueAsString(Backend), *Error.ToString()), bGenerated))
		{
			Live->Shutdown();
			return false;
		}
		AddInfo(FString::Printf(TEXT("%s: GenerateOutputsForState at %d in %.1f ms"), *UEnum::GetValueAsString(Backend), TestResolution, Seconds * 1000.0));

		// The live tool is not touched by the offline call.
		const TArray<FCharacterTattooBuilderSurfaceOutput> LiveRealtimeAfter = Live->GetOutputs();
		TestEqual(TEXT("T10: the live tool keeps its outputs"), LiveRealtimeAfter.Num(), LiveRealtimeBefore.Num());
		for (int32 Index = 0; Index < FMath::Min(LiveRealtimeAfter.Num(), LiveRealtimeBefore.Num()); ++Index)
		{
			TestTrue(TEXT("T10: same live render targets"), LiveRealtimeAfter[Index].Color == LiveRealtimeBefore[Index].Color && LiveRealtimeAfter[Index].Alpha == LiveRealtimeBefore[Index].Alpha);
			TestEqual(TEXT("T10: live revisions unaffected"), LiveRealtimeAfter[Index].Revision, LiveRealtimeBefore[Index].Revision);
		}
		TestTrue(TEXT("T10: the live state is unchanged"), Live->GetState() == LiveStateBefore);
		TestFalse(TEXT("T10: the live tool has nothing pending"), Live->IsBusy());

		TestEqual(TEXT("One output per surface"), Offline.Num(), Fixture.Config->Surfaces.Num());
		for (const FCharacterTattooBuilderSurfaceOutput& Output : Offline)
		{
			const FCharacterTattooBuilderSurfaceOutput* LiveOutput = FindOutput(LiveOutputs, Output.Surface);
			if (!TestNotNull(TEXT("Live output for the surface"), LiveOutput) || !TestTrue(TEXT("Targets"), Output.Color && Output.Alpha))
			{
				continue;
			}
			const FString Label = FString::Printf(TEXT("%s %s"), *UEnum::GetValueAsString(Backend), *Output.Surface.ToString());
			TestTrue(FString::Printf(TEXT("%s: has content"), *Label), Output.bHasContent);
			TestEqual(FString::Printf(TEXT("%s: same content flag as the live tool"), *Label), Output.bHasContent, LiveOutput->bHasContent);
			TestEqual(FString::Printf(TEXT("%s: resolution"), *Label), int32(Output.Color->SizeX), TestResolution);
			TestTrue(FString::Printf(TEXT("%s: outered to Request.Outer"), *Label), Output.Color->GetOuter() == Outer.Get() && Output.Alpha->GetOuter() == Outer.Get());
			TestTrue(FString::Printf(TEXT("%s: RF_Transient under a real outer"), *Label), Output.Color->HasAnyFlags(RF_Transient) && Output.Alpha->HasAnyFlags(RF_Transient));

			if (!bCanRender)
			{
				continue;
			}
			for (const bool bColor : { true, false })
			{
				TArray<FFloat16Color> A;
				TArray<FFloat16Color> B;
				if (!TestTrue(FString::Printf(TEXT("%s: read back"), *Label), ReadF16(bColor ? Output.Color : Output.Alpha, A) && ReadF16(bColor ? LiveOutput->Color : LiveOutput->Alpha, B)))
				{
					continue;
				}
				const FDiff Diff = Compare(A, B);
				const FString What = FString::Printf(TEXT("%s %s: mean %.6f, max %.6f, covered %lld / %lld"), *Label, bColor ? TEXT("colour") : TEXT("alpha"), Diff.Mean, Diff.Max, Diff.CoveredA, Diff.CoveredB);
				AddInfo(What);
				TestTrue(FString::Printf(TEXT("Equal to the live tool (%s)"), *What), Diff.Mean <= 1e-4 && Diff.Max <= 2.f / 255.f);
				TestTrue(FString::Printf(TEXT("Non-empty (%s)"), *What), Diff.CoveredA > 0);
			}
		}
		Live->Shutdown();
		LiveOutputs.Reset();
		Offline.Reset();
		TestEqual(TEXT("The transient tool is gone (only the live tool was added)"), CountTools(), ToolsBefore + 1);
	}

	// The transient package as outer keeps the targets transient.
	{
		TArray<FCharacterTattooBuilderSurfaceOutput> Offline;
		TestTrue(TEXT("Null outer"), UCharacterEditTattooBuilderTool::GenerateOutputsForState(Fixture.MakeRequest(State, MMed, ECharacterTattooBuilderBackend::CPU), Offline, Error));
		for (const FCharacterTattooBuilderSurfaceOutput& Output : Offline)
		{
			TestTrue(TEXT("Null outer: transient package, RF_Transient"), Output.Color && Output.Color->GetOuter() == GetTransientPackage() && Output.Color->HasAnyFlags(RF_Transient));
		}
	}

	// An empty recipe has no content (the inactive binding).
	{
		TArray<FCharacterTattooBuilderSurfaceOutput> Offline;
		TestTrue(TEXT("Empty state generates"), UCharacterEditTattooBuilderTool::GenerateOutputsForState(Fixture.MakeRequest(FCharacterTattooBuilderState(), MMed, ECharacterTattooBuilderBackend::CPU), Offline, Error));
		TestTrue(TEXT("Empty state: no content"), !Offline.IsEmpty() && !Offline.ContainsByPredicate([](const FCharacterTattooBuilderSurfaceOutput& InOutput) { return InOutput.bHasContent; }));
	}

	// Refusals: the live tool's ValidateForAssembly text, on both statics; nothing is returned.
	auto ExpectRefused = [this, &Fixture](const TCHAR* InWhat, const FCharacterTattooBuilderState& InState, FName InBody, const TCHAR* InExpected)
	{
		const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Live = Fixture.MakeTool(InState, InBody, ECharacterTattooBuilderBackend::CPU, TEXT("TattooBuilderLiveRefusal"));
		FText LiveReason;
		const bool bLiveValid = Live->ValidateForAssembly(LiveReason);
		Live->Shutdown();

		FText Reason;
		TestFalse(FString::Printf(TEXT("%s: ValidateStateForAssembly refuses"), InWhat),
			UCharacterEditTattooBuilderTool::ValidateStateForAssembly(Fixture.MakeRequest(InState, InBody, ECharacterTattooBuilderBackend::CPU), Reason));
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		FText Error;
		TestFalse(FString::Printf(TEXT("%s: GenerateOutputsForState refuses"), InWhat),
			UCharacterEditTattooBuilderTool::GenerateOutputsForState(Fixture.MakeRequest(InState, InBody, ECharacterTattooBuilderBackend::CPU), Outputs, Error));
		TestTrue(FString::Printf(TEXT("%s: no outputs"), InWhat), Outputs.IsEmpty());
		TestFalse(FString::Printf(TEXT("%s: the live tool refuses too"), InWhat), bLiveValid);
		TestEqual(FString::Printf(TEXT("%s: same reason as the live tool"), InWhat), Reason.ToString(), LiveReason.ToString());
		TestEqual(FString::Printf(TEXT("%s: GenerateOutputsForState keeps the reason"), InWhat), Error.ToString(), Reason.ToString());
		TestTrue(FString::Printf(TEXT("%s: '%s' mentions '%s'"), InWhat, *Reason.ToString(), InExpected), Reason.ToString().Contains(InExpected));
	};

	ExpectRefused(TEXT("Body without surface data"), State, TEXT("x_big"), TEXT("are not available for body 'x_big'"));
	{
		FCharacterTattooBuilderState Missing = State;
		Missing.Layers[1].Artwork = nullptr;
		ExpectRefused(TEXT("Missing artwork"), Missing, MMed, TEXT("no artwork"));
	}
	// A Body stamp anchored on the m_med topology: unresolved on f_med (the Face anchor of the neck stamp resolves on every body).
	{
		FCharacterTattooBuilderState StampOnly;
		StampOnly.Layers.Add(MakeStampLayer(BodyAnchor, FVector2D(4.0, 4.0), Fixture.Art.Get()));
		const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Live = Fixture.MakeTool(StampOnly, FMed, ECharacterTattooBuilderBackend::CPU, TEXT("TattooBuilderLiveAnchor"));
		const FCharacterTattooBuilderLayerIssue Issue = Live->GetLayerIssue(StampOnly.Layers[0].Id);
		Live->Shutdown();
		if (TestTrue(FString::Printf(TEXT("The stamp has an issue on f_med (%s)"), *Issue.Message.ToString()), Issue.Issue != ECharacterTattooBuilderLayerIssueReason::None))
		{
			ExpectRefused(TEXT("Unresolved anchor"), StampOnly, FMed, *Issue.Message.ToString());
		}
	}

	// Ambiguous overlap (the LayerIssues.AmbiguousOverlap fixture: f_med has a region at the feet of the right quad).
	{
		const FBox2f Region(FVector2f(0.625f, 0.75f), FVector2f(0.8125f, 0.875f));
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Ambiguous(MakeQuadSurfaceData({ Region }, TEXT("offline-quads-f_med"), TEXT("f_med")));
		const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfigWithBodies({ { FMed, Ambiguous.Get() } }));
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = UE::CharacterEditTools::Tattoo::MakeResolution(TestResolution);
		}
		FCharacterTattooBuilderState Feet;
		Feet.Layers.Add(MakeLayer(BodySurface, FVector2D(0.7, 0.78), FVector2D(0.2, 0.2), 0.f, Fixture.Art.Get(), 1.f, true, TEXT("Feet")));
		FCharacterTattooBuilderOfflineRequest Request;
		Request.Config = Config.Get();
		Request.State = Feet;
		Request.BodyId = FMed;
		Request.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
		FText AmbiguousReason;
		TestFalse(TEXT("Ambiguous overlap refused"), UCharacterEditTattooBuilderTool::ValidateStateForAssembly(Request, AmbiguousReason));
		TestTrue(FString::Printf(TEXT("Ambiguous overlap: the S2 message names the layer (%s)"), *AmbiguousReason.ToString()), AmbiguousReason.ToString().Contains(TEXT("Feet")));
		Feet.Layers[0].UV.Center = FVector2D(0.7, 0.5);
		Request.State = Feet;
		TestTrue(TEXT("Moved off the region: accepted"), UCharacterEditTattooBuilderTool::ValidateStateForAssembly(Request, AmbiguousReason));
	}

	// The request's own checks.
	{
		FCharacterTattooBuilderOfflineRequest NoConfig = Fixture.MakeRequest(State, MMed, ECharacterTattooBuilderBackend::CPU);
		NoConfig.Config = nullptr;
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		TestFalse(TEXT("No config refused"), UCharacterEditTattooBuilderTool::GenerateOutputsForState(NoConfig, Outputs, Error));
		TestEqual(TEXT("No config text"), Error.ToString(), FString(TEXT("The tattoo request has no Tattoo Builder config.")));

		FCharacterTattooBuilderOfflineRequest UnknownSurface = Fixture.MakeRequest(State, MMed, ECharacterTattooBuilderBackend::CPU);
		UnknownSurface.SurfaceMeshes.Add(TEXT("Tail"), nullptr);
		TestFalse(TEXT("Unknown surface refused"), UCharacterEditTattooBuilderTool::ValidateStateForAssembly(UnknownSurface, Reason));
		TestTrue(FString::Printf(TEXT("Unknown surface text (%s)"), *Reason.ToString()), Reason.ToString().Contains(TEXT("Tail")));
	}

	// CPU vs GPU time of the offline generation (whole call: transient tool, projection, composite, flush), logged.
	if (Backends.Num() == 2)
	{
		for (const int32 Resolution : { 512, 1024, 2048, 4096 })
		{
			for (const ECharacterTattooBuilderBackend Backend : Backends)
			{
				FCharacterTattooBuilderOfflineRequest Request = Fixture.MakeRequest(State, MMed, Backend);
				Request.Resolution = Resolution;
				TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
				const double StartSeconds = FPlatformTime::Seconds();
				const bool bGenerated = UCharacterEditTattooBuilderTool::GenerateOutputsForState(Request, Outputs, Error);
				const double Ms = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
				TestTrue(FString::Printf(TEXT("Benchmark %s %d"), *UEnum::GetValueAsString(Backend), Resolution), bGenerated);
				AddInfo(FString::Printf(TEXT("OfflineOutputsTiming,%s,%d,%d,%.2f"), *UEnum::GetValueAsString(Backend), Resolution, State.Layers.Num(), Ms));
				for (const FCharacterTattooBuilderSurfaceOutput& Output : Outputs)
				{
					for (UTextureRenderTarget2D* Target : { Output.Color.Get(), Output.Alpha.Get() })
					{
						if (Target)
						{
							Target->ReleaseResource();
						}
					}
				}
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
