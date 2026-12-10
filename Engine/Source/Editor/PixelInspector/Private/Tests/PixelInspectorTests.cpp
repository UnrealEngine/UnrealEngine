// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "PixelInspectorDetailsCustomization.h"
#include "PixelInspectorResult.h"
#include "PixelInspectorSampler.h"
#include "PixelInspectorSubsystem.h"
#include "PixelInspectorView.h"

#include "Components/StaticMeshComponent.h"
#include "EditorViewportClient.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IDetailsView.h"
#include "Materials/MaterialInterface.h"
#include "Math/Float16Color.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "PreviewScene.h"
#include "PropertyEditorModule.h"
#include "PropertyPath.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "Slate/SceneViewport.h"
#include "UObject/StrongObjectPtr.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "ShowFlags/ViewModeShowFlags.h"
#include "ShowFlags/VisualizeShowFlags.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPixelInspectorGBufferDetailsTest, "Editor.PixelInspector.GBufferDetails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPixelInspectorGBufferDetailsTest::RunTest(const FString& Parameters)
{
	const bool bAdaptive = Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(GMaxRHIShaderPlatform);
	int32 ExpectedFormat = -1;
	if (FParse::Value(FCommandLine::Get(), TEXT("PixelInspectorExpectedGBuffer="), ExpectedFormat))
	{
		TestEqual(TEXT("Active GBuffer format matches this test launch"), int32(bAdaptive), ExpectedFormat);
	}
	AddInfo(FString::Printf(TEXT("Testing %s GBuffer details"), bAdaptive ? TEXT("adaptive") : TEXT("blendable/legacy")));

	const TStrongObjectPtr<UPixelInspectorView> View(NewObject<UPixelInspectorView>());
	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	const TSharedRef<IDetailsView> Details = PropertyEditor.CreateDetailView(FDetailsViewArgs());
	Details->RegisterInstancedCustomPropertyLayout(UPixelInspectorView::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FPixelInspectorDetailsCustomization::MakeInstance));

	// Unavailable pixels must keep the same mode-specific layout as valid material samples.
	for (bool bValid : { false, true })
	{
		View->Substrate.bIsValid = bValid && bAdaptive;
		View->bGBufferValid = bValid && !bAdaptive;
		Details->SetObject(View.Get(), true);
		const TArray<FPropertyPath> Paths = Details->GetPropertiesInOrderDisplayed();
		auto HasProperty = [&Paths](FName Name)
		{
			return Paths.ContainsByPredicate([Name](const FPropertyPath& Path)
			{
				return Path.IsValid() && Path.GetLeafMostProperty().Property.IsValid()
					&& Path.GetLeafMostProperty().Property->GetFName() == Name;
			});
		};
		const FString Context = bValid ? TEXT("Valid sample: ") : TEXT("Unavailable sample: ");
		TestEqual(Context + TEXT("Legacy base color is visible only for blendable/legacy"),
			HasProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, BaseColor)), !bAdaptive);
		TestEqual(Context + TEXT("Substrate closure count is visible only for adaptive"),
			HasProperty(GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, ClosureCount)), bAdaptive);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPixelInspectorFinalColorTest, "Editor.PixelInspector.FinalColor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPixelInspectorFinalColorTest::RunTest(const FString& Parameters)
{
	PixelInspector::PixelInspectorResult Result;
	// Standard ST 2084 code values for 100, 1000 and 10000 nits, independent of the decoder implementation.
	TArray<FLinearColor> Colors = { FLinearColor(0.5080784f, 0.7518271f, 1.f, 0.25f) };
	for (EDisplayOutputFormat Device : { EDisplayOutputFormat::HDR_ST2084, EDisplayOutputFormat::HDR_ACES_2000nit_ST2084_DEPRECATED })
	{
		Result.DecodeFinalColor(Colors, 2.f, true, Device, EDisplayColorGamut::sRGB_D65);
		TestTrue(TEXT("PQ decodes to 100-nit units without display gamma"), Result.FinalColor[0].Equals(FLinearColor(1.f, 10.f, 100.f, 0.9375f), 0.003f));
	}

	Colors = { FLinearColor(-0.25f, 1.25f, 12.5f, 0.25f) };
	for (EDisplayOutputFormat Device : { EDisplayOutputFormat::HDR_scRGB, EDisplayOutputFormat::HDR_ACES_2000nit_ScRGB_DEPRECATED })
	{
		Result.DecodeFinalColor(Colors, 2.f, false, Device, EDisplayColorGamut::sRGB_D65);
		TestTrue(TEXT("scRGB rescales 80-nit white, preserving negatives and highlights"), Result.FinalColor[0].Equals(FLinearColor(-0.2f, 1.f, 10.f, 1.f), 1.e-4f));
	}

	Colors = { FLinearColor(0.5080784f, 0.f, 0.f, 0.f) };
	Result.DecodeFinalColor(Colors, 2.2f, false, EDisplayOutputFormat::HDR_ST2084, EDisplayColorGamut::Rec2020_D65);
	TestTrue(TEXT("Rec.2020 red is converted to linear Rec.709"), Result.FinalColor[0].Equals(FLinearColor(1.66049f, -0.12455f, -0.01815f, 1.f), 0.001f));

	Colors = { FLinearColor(-0.5f, 0.5f, 2.f, 0.25f) };
	Result.DecodeFinalColor(Colors, 2.f, true, EDisplayOutputFormat::SDR_sRGB, EDisplayColorGamut::Rec2020_D65);
	TestTrue(TEXT("SDR and gamma-only output preserve signed gamma decoding and alpha"), Result.FinalColor[0].Equals(FLinearColor(-0.25f, 0.25f, 4.f, 0.9375f)));
	Result.DecodeFinalColor(Colors, 1.f, false, EDisplayOutputFormat::SDR_sRGB, EDisplayColorGamut::sRGB_D65);
	TestTrue(TEXT("Already-linearized 8-bit SDR is not decoded twice"), Result.FinalColor[0].Equals(FLinearColor(-0.5f, 0.5f, 2.f, 1.f)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPixelInspectorCustomDataTest, "Editor.PixelInspector.CustomData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPixelInspectorCustomDataTest::RunTest(const FString& Parameters)
{
	using namespace PixelInspector;
	TArray<FFloat16Color> BufferA = { FFloat16Color(FLinearColor(0.5f, 0.5f, 1.f, 0.f)) };
	TArray<FFloat16Color> BufferBCD = {
		FFloat16Color(FLinearColor(0.f, 0.5f, 1.f, PIXEL_INSPECTOR_SHADINGMODELID_CLOTH / 255.f)),
		FFloat16Color(FLinearColor::White),
		FFloat16Color(FLinearColor(0.5f, 0.25f, 0.75f, 0.5f)) };
	PixelInspectorResult Result;
	Result.DecodeBufferData(BufferA, BufferBCD, false);
	TestEqual(TEXT("Cloth shading model"), Result.ShadingModel, MSM_Cloth);
	TestTrue(TEXT("Cloth undoes shader square-root encoding"), Result.SubSurfaceColor.Equals(FLinearColor(0.25f, 0.0625f, 0.5625f, 1.f)));
	TestEqual(TEXT("Cloth blend weight"), Result.Cloth, 0.5f);

	BufferBCD[0] = FFloat16Color(FLinearColor(0.f, 0.5f, 1.f, PIXEL_INSPECTOR_SHADINGMODELID_HAIR / 255.f));
	for (int32 SignX : { -1, 1 })
	{
		for (int32 SignY : { -1, 1 })
		{
			// Encoded directions in all four quadrants of the negative-Z hemisphere.
			BufferBCD[2] = FFloat16Color(FLinearColor(0.5f + SignX * 0.375f, 0.5f + SignY * 0.375f, 0.25f, 0.f));
			Result.DecodeBufferData(BufferA, BufferBCD, false);
			TestTrue(TEXT("Hair octahedral decode preserves independent XY signs"),
				Result.WorldNormal.Equals(FVector(SignX, SignY, -2).GetSafeNormal(), 1.e-6));
			TestEqual(TEXT("Hair back lighting"), Result.BackLit, 0.25f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPixelInspectorContextCoordinatesTest, "Editor.PixelInspector.ContextCoordinates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPixelInspectorContextCoordinatesTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UPixelInspectorView> View(NewObject<UPixelInspectorView>());
	FPixelInspectorSample Sample;
	Sample.ViewportId = 17;
	Sample.ViewportSize = FIntPoint(140, 120);
	Sample.ViewRect = FIntRect(20, 10, 120, 110);
	Sample.Coordinate = FIntPoint(70, 60);
	Sample.FinalColorContext.Init(FLinearColor::Red, 49);
	Sample.FinalColorContextValid.Init(true, 49);

	struct FCase
	{
		int32 TextureSize;
		int32 Column;
		bool bReachable;
		FIntPoint Expected;
	};
	// Expected viewport pixels are independently chosen texel centers. At 200% and 300%,
	// neighboring texture texels can have no integer viewport pixel that selects them.
	const FCase Cases[] = {
		{ 50, 3, true, FIntPoint(70, 60) },
		{ 50, 4, true, FIntPoint(73, 61) },
		{ 100, 2, true, FIntPoint(69, 60) },
		{ 100, 4, true, FIntPoint(71, 60) },
		{ 125, 4, true, FIntPoint(71, 60) },
		{ 125, 2, false, FIntPoint::ZeroValue },
		{ 200, 4, false, FIntPoint::ZeroValue },
		{ 200, 5, true, FIntPoint(71, 60) },
		{ 300, 4, false, FIntPoint::ZeroValue },
		{ 300, 6, true, FIntPoint(71, 60) },
	};
	for (const FCase& Case : Cases)
	{
		Sample.FinalColorViewSize = FIntPoint(Case.TextureSize, Case.TextureSize);
		View->SetFromSample(Sample);
		FIntPoint Coordinate;
		const FString Label = FString::Printf(TEXT("%d%% column %d"), Case.TextureSize, Case.Column);
		const bool bReachable = View->GetContextCoordinate(3, Case.Column, Coordinate);
		TestEqual(Label + TEXT(" reachable"), bReachable, Case.bReachable);
		if (bReachable && Case.bReachable)
		{
			TestEqual(Label + TEXT(" coordinate"), Coordinate, Case.Expected);
		}
	}

	Sample.FinalColorViewSize = Sample.ViewRect.Size();
	Sample.Coordinate = Sample.ViewRect.Min;
	Sample.FinalColorContextValid[24] = false;
	View->SetFromSample(Sample);
	FIntPoint Coordinate;
	TestFalse(TEXT("A left neighbor cannot enter the letterbox"), View->GetContextCoordinate(3, 2, Coordinate));
	TestFalse(TEXT("An unavailable center cannot be clicked"), View->GetContextCoordinate(3, 3, Coordinate));
	TestTrue(TEXT("An unavailable center displays the sentinel"), View->FinalColor.Equals(FLinearColor::Green));
	TestFalse(TEXT("A negative row is rejected"), View->GetContextCoordinate(-1, 3, Coordinate));
	TestFalse(TEXT("A column beyond the grid is rejected"), View->GetContextCoordinate(3, 7, Coordinate));

	// A shorter replacement snapshot must clear colors and validity from the previous sample.
	Sample.FinalColorContext.Reset();
	Sample.FinalColorContextValid.Reset();
	View->SetFromSample(Sample);
	TestFalse(TEXT("Previous context validity is discarded"), View->GetContextCoordinate(3, 4, Coordinate));
	TestTrue(TEXT("Previous context colors are discarded"), View->FinalColorContext[25].Equals(FLinearColor::Green));
	return true;
}

namespace PixelInspector::Tests
{
	class FSamplerViewportClient : public FEditorViewportClient
	{
	public:
		explicit FSamplerViewportClient(FPreviewScene& Scene) : FEditorViewportClient(nullptr, &Scene)
		{
			SetViewportType(LVT_Perspective);
			SetViewMode(VMI_Lit);
			SetRealtime(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetScreenPercentage(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetAntiAliasing(false);
		}

		void SetLetterbox(bool bEnabled)
		{
			bUseControllingActorViewInfo = bEnabled;
			ControllingActorViewInfo.bConstrainAspectRatio = bEnabled;
			AspectRatio = ControllingActorViewInfo.AspectRatio = 2.f;
		}
	};

	struct FSamplerViewport
	{
		FPreviewScene Scene{FPreviewScene::ConstructionValues()};
		TStrongObjectPtr<UStaticMeshComponent> Mesh{NewObject<UStaticMeshComponent>()};
		TSharedRef<FSamplerViewportClient> Client = MakeShared<FSamplerViewportClient>(Scene);
		TSharedRef<FSceneViewport> Viewport = FSceneViewport::Create(TStrongPtrVariant<FViewportClient>(Client), nullptr);

		FSamplerViewport()
		{
			Client->Viewport = &Viewport.Get();
			Viewport->SetInitialSize(FIntPoint(320, 240));
			Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
			Mesh->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")));
			Scene.AddComponent(Mesh.Get(), FTransform(FRotator::ZeroRotator, FVector(200, 0, 0), FVector(2)));
			Client->SetViewLocation(FVector::ZeroVector);
			Client->SetViewRotation(FRotator::ZeroRotator);
		}

		~FSamplerViewport()
		{
			Client->Viewport = nullptr;
			Scene.RemoveComponent(Mesh.Get());
		}

		int32 GetId() const
		{
			return static_cast<int32>(Client->ViewState.GetForWorld(Client->GetWorld())->GetViewKey());
		}
	};

	class FCheckPixelBatch final : public IAutomationLatentCommand
	{
	public:
		FCheckPixelBatch(FAutomationTestBase* InTest, UPixelInspectorSubsystem* InSubsystem,
			UAsyncFunctionResultPixelInspectorBatch* InResult, TSharedRef<FSamplerViewport> InViewport, TArray<FIntPoint> InCoordinates)
			: Test(InTest), Subsystem(InSubsystem), Result(InResult), ViewportFixture(InViewport), ViewportId(InViewport->GetId())
			, Coordinates(MoveTemp(InCoordinates)), Deadline(FPlatformTime::Seconds() + 20.0)
		{
		}

		virtual ~FCheckPixelBatch() override
		{
			// The test owns an uninitialized subsystem instance; settle any request and let GC release the sampler.
			Subsystem->CancelSampling();
		}

		virtual bool Update() override
		{
			if (!Result->bIsComplete && FPlatformTime::Seconds() < Deadline)
			{
				// Keep the frame coming even if the editor is throttled; the sampler only draws paused viewports itself.
				if (FEditorViewportClient* Client = PixelInspector::FindViewport(ViewportId); Client && Client->Viewport && Client->IsRealtime())
				{
					Client->Viewport->DrawAndSubmit();
				}
				return false;
			}
			if (!Test->TestTrue(TEXT("GPU batch completes"), Result->bIsComplete)
				|| !Test->TestTrue(TEXT("GPU batch succeeds: ") + Result->Error, Result->Error.IsEmpty()))
			{
				return true;
			}
			Test->TestFalse(TEXT("Completion releases the pending request"), Subsystem->IsSampling());
			if (!Test->TestEqual(TEXT("Batch retains duplicates"), Result->Value.Num(), Coordinates.Num()))
			{
				return true;
			}
			for (int32 Index = 0; Index < Coordinates.Num(); ++Index)
			{
				const FPixelInspectorSample& Sample = Result->Value[Index];
				Test->TestEqual(TEXT("Requested coordinate order"), Sample.Coordinate, Coordinates[Index]);
				Test->TestEqual(TEXT("Requested viewport"), Sample.ViewportId, ViewportId);
				Test->TestEqual(TEXT("One rendered frame per batch"), Sample.FrameNumber, Result->Value[0].FrameNumber);
				const bool bInside = Sample.ViewRect.Contains(Sample.Coordinate);
				Test->TestEqual(TEXT("Only rendered pixels are valid"), Sample.bIsValid, bInside);
				Test->TestEqual(TEXT("Context has 49 colors"), Sample.FinalColorContext.Num(), 49);
				Test->TestEqual(TEXT("Context has 49 validity flags"), Sample.FinalColorContextValid.Num(), 49);
				const bool bHasMaterialData = Sample.bGBufferValid || Sample.bCustomDataValid || Sample.Substrate.bIsValid;
				if (!bInside)
				{
					Test->TestFalse(TEXT("Letterbox has no valid context cells"), Sample.FinalColorContextValid.Contains(true));
					Test->TestFalse(TEXT("Letterbox has no material data"), bHasMaterialData);
				}
				else if (Stage > 0)
				{
					Test->TestFalse(TEXT("Overridden or unlit materials are unavailable"), bHasMaterialData);
				}
			}
			if (Stage > 0)
			{
				Test->TestEqual(TEXT("Letterbox bounds"), Result->Value[0].ViewRect, FIntRect(0, 40, 320, 200));
			}
			else
			{
				const FPixelInspectorSample& Center = Result->Value[0];
				const bool bAdaptive = Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(GMaxRHIShaderPlatform);
				Test->TestEqual(TEXT("Lit mesh has adaptive material data only in adaptive mode"), Center.Substrate.bIsValid, bAdaptive);
				Test->TestEqual(TEXT("Lit mesh has legacy material data only in blendable/legacy mode"), Center.bGBufferValid, !bAdaptive);
				const FVector Normal = bAdaptive ? Center.Substrate.Normal : Center.Normal;
				const float Roughness = bAdaptive ? Center.Substrate.Roughness : Center.Roughness;
				Test->TestTrue(TEXT("Lit mesh normal is normalized"), FMath::IsNearlyEqual(Normal.SizeSquared(), 1.0, 0.02));
				Test->TestTrue(TEXT("Lit mesh normal faces the camera"), Normal.X < -0.98);
				Test->TestTrue(TEXT("Lit mesh roughness is in range"), Roughness >= 0.f && Roughness <= 1.f);
				if (bAdaptive)
				{
					Test->TestEqual(TEXT("Simple cube material stores one closure"), Center.Substrate.ClosureCount, 1);
				}
				Test->AddInfo(FString::Printf(TEXT("Material readback: adaptive=%d legacy=%d closures=%d normal=%s roughness=%f"),
					Center.Substrate.bIsValid, Center.bGBufferValid, Center.Substrate.ClosureCount, *Normal.ToString(), Roughness));
			}
			Test->TestTrue(TEXT("Duplicate coordinates have identical final color"), Result->Value[0].FinalColor.Equals(Result->Value[2].FinalColor));
			Test->TestTrue(TEXT("Duplicate coordinates have identical HDR color"),
				Result->Value[0].SceneColorBeforeTonemap.Equals(Result->Value[2].SceneColorBeforeTonemap));

			TArray<EViewModeIndex> Modes = { VMI_Lit, VMI_Unlit, VMI_LightingOnly, VMI_Lit_DetailLighting, VMI_ReflectionOverride };
			const IConsoleVariable* PathTracing = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PathTracing"));
			if (IsRayTracingEnabled() && PathTracing && PathTracing->GetInt() != 0)
			{
				Modes.Add(VMI_PathTracing);
			}
			if (++Stage <= Modes.Num())
			{
				ViewportFixture->Client->SetLetterbox(true);
				if (Stage < Modes.Num())
				{
					ViewportFixture->Client->SetViewMode(Modes[Stage]);
					if (Modes[Stage] == VMI_Unlit)
					{
						FPixelSampler Rejected;
						Test->TestFalse(TEXT("Default Unlit rejects its minimal post-processing path"),
							Rejected.Start(ViewportId, { Coordinates[0] }, true).IsEmpty());
						ViewportFixture->Client->EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetPostProcessing(true);
					}
					if (Modes[Stage] == VMI_PathTracing)
					{
						// Compile first-use pipelines before starting the sample timeout.
						ViewportFixture->Viewport->DrawAndSubmit();
						FlushRenderingCommands();
					}
					Test->AddInfo(FString::Printf(TEXT("Sampling view mode %d with letterboxing"), int32(Modes[Stage])));
				}
				else
				{
					// An entirely invalid batch must also complete without reading stale staging data.
					Coordinates = { FIntPoint(0, 0), FIntPoint(319, 239), FIntPoint(0, 0) };
				}
				Result.Reset(Subsystem->SamplePixels(ViewportId, Coordinates, true));
				Deadline = FPlatformTime::Seconds() + 20.0;
				return !Test->TestNotNull(TEXT("Next view-mode batch is accepted"), Result.Get());
			}

			const FLinearColor CompletedColor = Result->Value[0].FinalColor;
			const TStrongObjectPtr<UAsyncFunctionResultPixelInspector> Canceled(Subsystem->SamplePixel(ViewportId, Coordinates[0], true));
			if (Test->TestNotNull(TEXT("A subsequent request is accepted"), Canceled.Get()))
			{
				Subsystem->CancelSampling();
				Test->TestTrue(TEXT("Cancellation completes the result with an error"), Canceled->bIsComplete && !Canceled->Error.IsEmpty());
				Test->TestFalse(TEXT("Cancellation releases the pending request"), Subsystem->IsSampling());
				Test->TestTrue(TEXT("Cancellation preserves completed snapshots"), Result->Error.IsEmpty() && Result->Value[0].FinalColor.Equals(CompletedColor));
			}
			return true;
		}

	private:
		FAutomationTestBase* Test;
		TStrongObjectPtr<UPixelInspectorSubsystem> Subsystem;
		TStrongObjectPtr<UAsyncFunctionResultPixelInspectorBatch> Result;
		TSharedRef<FSamplerViewport> ViewportFixture;
		int32 ViewportId;
		TArray<FIntPoint> Coordinates;
		double Deadline;
		int32 Stage = 0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPixelInspectorGpuBatchTest, "Editor.PixelInspector.GpuBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FPixelInspectorGpuBatchTest::RunTest(const FString& Parameters)
{
	// Own the viewport and subsystem so the test also runs without a visible editor pane.
	const TStrongObjectPtr<UPixelInspectorSubsystem> Subsystem(NewObject<UPixelInspectorSubsystem>());
	const TSharedRef<PixelInspector::Tests::FSamplerViewport> Viewport = MakeShared<PixelInspector::Tests::FSamplerViewport>();
	const FEngineShowFlags SavedFlags = Viewport->Client->EngineShowFlags;
	const FEngineShowFlags::EShowFlag UnsupportedFlags[] = {
		FVisualizeShowFlags::IndexOf(FVisualizeShowFlags::EIndex::VisualizeDistanceFieldAO), FVisualizeShowFlags::IndexOf(FVisualizeShowFlags::EIndex::VisualizeShadingModels),
		FVisualizeShowFlags::IndexOf(FVisualizeShowFlags::EIndex::VisualizeVolumetricCloudConservativeDensity), FViewModeShowFlags::IndexOf(FViewModeShowFlags::EIndex::ShaderComplexity),
		FVisualizeShowFlags::IndexOf(FVisualizeShowFlags::EIndex::VisualizeDOF) };
	for (FEngineShowFlags::EShowFlag Flag : UnsupportedFlags)
	{
		Viewport->Client->EngineShowFlags.SetSingleFlag(Flag, true);
		PixelInspector::FPixelSampler Sampler;
		TestFalse(TEXT("Unsupported capture configuration is rejected immediately"), Sampler.Start(Viewport->GetId(), { FIntPoint(160, 120) }, true).IsEmpty());
		Viewport->Client->EngineShowFlags = SavedFlags;
	}
	PixelInspector::FPixelSampler Sampler;
	TestFalse(TEXT("Outside-viewport coordinates remain errors"), Sampler.Start(Viewport->GetId(), { FIntPoint(-1, 0) }, true).IsEmpty());
	TArray<FIntPoint> Coordinates = { FIntPoint(160, 120), FIntPoint(161, 120), FIntPoint(160, 120) };
	while (Coordinates.Num() < 256)
	{
		const int32 Index = Coordinates.Num();
		Coordinates.Add(FIntPoint((Index % 16) * 319 / 15, (Index / 16) * 239 / 15));
	}
	UAsyncFunctionResultPixelInspectorBatch* Result = Subsystem->SamplePixels(Viewport->GetId(), Coordinates, true);
	if (!TestNotNull(TEXT("A scattered batch is accepted"), Result))
	{
		return false;
	}
	TestTrue(TEXT("Batch is pending before any render tick"), Subsystem->IsSampling() && !Result->bIsComplete);
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<PixelInspector::Tests::FCheckPixelBatch>(
		this, Subsystem.Get(), Result, Viewport, MoveTemp(Coordinates)));
	return true;
}

namespace PixelInspector::Tests
{
	/** Destroys samplers while their copies are queued, recording, submitted or decoding, to catch readback lifetime bugs. */
	class FReleaseWhileSampling final : public IAutomationLatentCommand
	{
	public:
		FReleaseWhileSampling(FAutomationTestBase* InTest, int32 InViewportId, FIntPoint InSize)
			: Test(InTest), ViewportId(InViewportId), Size(InSize)
		{
		}

		virtual bool Update() override
		{
			FEditorViewportClient* Client = PixelInspector::FindViewport(ViewportId);
			if (!Client || Client->Viewport->GetSizeXY() != Size)
			{
				Test->AddError(TEXT("The sampled viewport closed or resized during the stress test."));
				return true;
			}
			if (Sampler)
			{
				TArray<FPixelInspectorSample> Samples;
				FString Error;
				Sampler->Poll(Samples, Error);
				// Vary the lifetime so destruction lands at different points of the render pipeline.
				if (FramesAlive++ < Iteration % 4)
				{
					Client->Viewport->DrawAndSubmit();
					return false;
				}
				Sampler.Reset();
				++Iteration;
			}
			if (Iteration >= NumIterations)
			{
				return true;
			}
			// Alternate single pixels with viewport-spanning batches.
			const FIntPoint Max = Size - FIntPoint(1, 1);
			const TArray<FIntPoint> Coordinates = Iteration % 2 == 0
				? TArray<FIntPoint>{ Size / 2 }
				: TArray<FIntPoint>{ FIntPoint::ZeroValue, Max, FIntPoint(Max.X, 0), FIntPoint(0, Max.Y) };
			Sampler = MakeUnique<FPixelSampler>();
			const FString Error = Sampler->Start(ViewportId, Coordinates, true);
			if (!Error.IsEmpty())
			{
				Test->AddError(Error);
				return true;
			}
			FramesAlive = 0;
			Client->Viewport->DrawAndSubmit();
			return false;
		}

	private:
		static constexpr int32 NumIterations = 200;
		FAutomationTestBase* Test;
		int32 ViewportId;
		FIntPoint Size;
		TUniquePtr<FPixelSampler> Sampler;
		int32 Iteration = 0;
		int32 FramesAlive = 0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPixelInspectorReleaseWhileSamplingTest, "Editor.PixelInspector.ReleaseWhileSampling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter | EAutomationTestFlags::NonNullRHI)

bool FPixelInspectorReleaseWhileSamplingTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UPixelInspectorSubsystem> Subsystem(NewObject<UPixelInspectorSubsystem>());
	for (const FPixelInspectorViewport& Viewport : Subsystem->GetViewports())
	{
		FEditorViewportClient* Client = PixelInspector::FindViewport(Viewport.ViewportId);
		if (!Viewport.bIsLevelViewport || Viewport.Size.GetMin() < 16 || !Client || !Client->IsVisible() || !PixelInspector::CanSampleViewport(*Client))
		{
			continue;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(
			MakeShared<PixelInspector::Tests::FReleaseWhileSampling>(this, Viewport.ViewportId, Viewport.Size));
		return true;
	}
	AddWarning(TEXT("Skipped: release stress coverage requires a visible lit deferred level-editor viewport of at least 16x16 pixels."));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
