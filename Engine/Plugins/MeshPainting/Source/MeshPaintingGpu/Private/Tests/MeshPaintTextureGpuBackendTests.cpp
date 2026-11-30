// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "Math/Box2D.h"
#include "Math/IntRect.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintCore.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintSession.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTextureGpuBackend.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "Templates/Function.h"
#include "TextureCompiler.h"
#include "Tests/MeshPaintGpuTestUtils.h"
#include "Tests/MeshPaintTestComponents.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	static void RunStroke(UStaticMeshComponent* InComponent, FMeshPaintBrush const& InBrush, TConstArrayView<FMeshPaintDab> InDabs, const bool bInCancel = false)
	{
		UMeshComponent* Components[] = { InComponent };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, InBrush, INVTEXT("Mesh paint test stroke"));
		Stroke.ApplyDabs(InDabs);
		if (bInCancel)
		{
			Stroke.Cancel();
		}
		else
		{
			Stroke.End();
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendApplyTest, "Editor.MeshPainting.Gpu.TextureBackend.Apply", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendApplyTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FTestPaintScene Scene;
	Tests::FTestPaintScene OtherScene;
	if (!Scene.IsValid() || !OtherScene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	const FVector Center = FVector::ZeroVector;
	const FVector Outside(40.0, 0.0, 0.0);
	const auto SampleAt = [](FTextureGpuBackend const& InBackend, FVector const& InLocation) -> FMeshPaintSample
	{
		return InBackend.Sample(MakeArrayView(&InLocation, 1), 1.0f)[0];
	};

	FMeshPaintBrush Brush;
	Brush.Radius = 20.0f;
	Brush.Strength = 1.0f;
	Brush.Falloff = 0.5f;
	Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);

	FMeshPaintDab CenterDab;
	CenterDab.Location = Center;
	CenterDab.Normal = FVector::UpVector;

	FLinearColor StartColor;
	{
		FTextureGpuBackend Backend;
		if (!TestTrue(TEXT("Static mesh component is accepted"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
		{
			return false;
		}
		const FMeshPaintSample StartSample = SampleAt(Backend, Center);
		TestTrue(TEXT("The surface can be sampled before any paint"), StartSample.bValid);
		StartColor = StartSample.Color;

		Backend.ApplyDabs(MakeArrayView(&CenterDab, 1), Brush);
		TestTrue(TEXT("Center is painted"), SampleAt(Backend, Center).Color.Equals(FLinearColor(0.0f, 0.0f, 1.0f, StartColor.A), 0.01f));
		TestTrue(TEXT("Outside the radius is untouched"), SampleAt(Backend, Outside).Color.Equals(StartColor, 0.001f));

		TArray<FMeshPaintTargetKey> PaintedTargets;
		Backend.GetPaintedTargets(PaintedTargets);
		TestEqual(TEXT("Target is reported painted"), PaintedTargets.Num(), 1);
		Backend.Cancel();
	}

	// A dab far from the mesh.
	{
		FTextureGpuBackend Backend;
		Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component));
		FMeshPaintDab FarDab = CenterDab;
		FarDab.Location = FVector(5000.0, 0.0, 0.0);
		Backend.ApplyDabs(MakeArrayView(&FarDab, 1), Brush);

		TArray<FMeshPaintTargetKey> PaintedTargets;
		Backend.GetPaintedTargets(PaintedTargets);
		TestEqual(TEXT("A miss paints nothing"), PaintedTargets.Num(), 0);
		TestTrue(TEXT("A miss leaves the center untouched, and the cancelled paint is gone"), SampleAt(Backend, Center).Color.Equals(StartColor, 0.001f));
		Backend.Cancel();
	}

	// More dabs than a pass takes, in one call and one by one. The dabs are spread along a line, so the far end is only
	// painted if the dabs after the first pass are applied too.
	{
		FMeshPaintBrush SmallBrush = Brush;
		SmallBrush.Radius = 5.0f;
		SmallBrush.Strength = 0.5f;
		TArray<FMeshPaintDab> ManyDabs;
		for (int32 DabIndex = 0; DabIndex < 100; ++DabIndex)
		{
			FMeshPaintDab& Dab = ManyDabs.Add_GetRef(CenterDab);
			Dab.Location = FVector(-40.0 + 0.8 * DabIndex, 0.0, 0.0);
		}
		const FVector LastDabLocation = ManyDabs.Last().Location;

		FTextureGpuBackend BatchedBackend;
		BatchedBackend.BeginTarget(FMeshPaintTargetKey(Scene.Component));
		BatchedBackend.ApplyDabs(ManyDabs, SmallBrush);
		const FLinearColor Batched = SampleAt(BatchedBackend, LastDabLocation).Color;
		BatchedBackend.Cancel();

		FTextureGpuBackend OneByOneBackend;
		OneByOneBackend.BeginTarget(FMeshPaintTargetKey(OtherScene.Component));
		for (FMeshPaintDab const& Dab : ManyDabs)
		{
			OneByOneBackend.ApplyDabs(MakeArrayView(&Dab, 1), SmallBrush);
		}
		const FLinearColor OneByOne = SampleAt(OneByOneBackend, LastDabLocation).Color;
		OneByOneBackend.Cancel();

		TestEqual(TEXT("The last dab of a large batch is applied"), Batched.B, StartColor.B + (1.0f - StartColor.B) * 0.5f, 0.03f);
		TestTrue(TEXT("A large batch matches the same dabs one by one"), Batched.Equals(OneByOne, 0.002f));
	}

	// The plane faces +Z, so a dab that faces -Z sees its back.
	{
		FTextureGpuBackend Backend;
		Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component));
		FMeshPaintDab BackDab = CenterDab;
		BackDab.Normal = -FVector::UpVector;
		Backend.ApplyDabs(MakeArrayView(&BackDab, 1), Brush);
		TestTrue(TEXT("Back facing texels are skipped"), SampleAt(Backend, Center).Color.Equals(StartColor, 0.001f));
		{
			TArray<FMeshPaintTargetKey> PaintedTargets;
			Backend.GetPaintedTargets(PaintedTargets);
			TestEqual(TEXT("A dab that reaches the mesh counts as paint, even on back faces"), PaintedTargets.Num(), 1);
		}

		// Inside the bounding sphere of the brush, but further from the surface than the brush is deep.
		FMeshPaintDab HoverDab = CenterDab;
		HoverDab.Location = FVector(0.0, 0.0, Brush.Radius * 1.2);
		Backend.ApplyDabs(MakeArrayView(&HoverDab, 1), Brush);
		{
			TArray<FMeshPaintTargetKey> PaintedTargets;
			Backend.GetPaintedTargets(PaintedTargets);
			TestEqual(TEXT("A dab whose bounds reach the mesh counts as paint, even out of reach"), PaintedTargets.Num(), 1);
		}

		FMeshPaintBrush BothSidesBrush = Brush;
		BothSidesBrush.bOnlyFrontFacing = false;
		Backend.ApplyDabs(MakeArrayView(&BackDab, 1), BothSidesBrush);
		TestTrue(TEXT("Back facing texels are painted when the brush allows it"), SampleAt(Backend, Center).Color.Equals(FLinearColor(0.0f, 0.0f, 1.0f, StartColor.A), 0.01f));
		Backend.Cancel();
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/** Checks the stroke opacity model on a backend: the dabs of a stroke don't add up, strokes do. */
	static void TestStrokeOpacity(FAutomationTestBase& InOutTest, TCHAR const* InBackendName, TFunctionRef<TUniquePtr<IMeshPaintTargetBackend>()> InMakeBackend)
	{
		FTestPaintScene Scene;
		if (!Scene.IsValid())
		{
			InOutTest.AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return;
		}

		const FVector Center = FVector::ZeroVector;
		const auto SampleCenter = [&Center](IMeshPaintTargetBackend const& InBackend) -> FLinearColor
		{
			return InBackend.Sample(MakeArrayView(&Center, 1), 1.0f)[0].Color;
		};
		const auto Describe = [InBackendName](TCHAR const* InWhat) -> FString
		{
			return FString::Printf(TEXT("%s: %s"), InBackendName, InWhat);
		};

		FMeshPaintBrush Brush;
		Brush.Radius = 20.0f;
		Brush.Strength = 0.5f;
		Brush.Falloff = 0.5f;
		Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);

		FMeshPaintDab CenterDab;
		CenterDab.Location = Center;
		CenterDab.Normal = FVector::UpVector;

		float StartBlue = 0.0f;
		{
			const TUniquePtr<IMeshPaintTargetBackend> Backend = InMakeBackend();
			Backend->BeginTarget(FMeshPaintTargetKey(Scene.Component));
			StartBlue = SampleCenter(*Backend).B;

			TArray<FMeshPaintDab> ManyDabs;
			ManyDabs.Init(CenterDab, 30);
			Backend->ApplyDabs(ManyDabs, Brush);
			InOutTest.TestEqual(Describe(TEXT("thirty dabs in one place paint as much as one")), SampleCenter(*Backend).B, StartBlue + (1.0f - StartBlue) * 0.5f, 0.005f);
			Backend->Cancel();
		}

		// Two dabs 10 units apart with a falloff that starts at the center. Midway, each has a coverage of 0.75.
		{
			FMeshPaintBrush WideBrush = Brush;
			WideBrush.Strength = 1.0f;
			WideBrush.Falloff = 1.0f;
			FMeshPaintDab Dabs[2] = { CenterDab, CenterDab };
			Dabs[0].Location = FVector(-5.0, 0.0, 0.0);
			Dabs[1].Location = FVector(5.0, 0.0, 0.0);

			const TUniquePtr<IMeshPaintTargetBackend> Backend = InMakeBackend();
			Backend->BeginTarget(FMeshPaintTargetKey(Scene.Component));
			Backend->ApplyDabs(Dabs, WideBrush);
			InOutTest.TestEqual(Describe(TEXT("overlapping dabs take the larger coverage, not the sum")), SampleCenter(*Backend).B, StartBlue + (1.0f - StartBlue) * 0.75f, 0.03f);
			Backend->Cancel();
		}

		// Two strokes do add up: the second starts from the result of the first.
		{
			for (int32 StrokeIndex = 0; StrokeIndex < 2; ++StrokeIndex)
			{
				const TUniquePtr<IMeshPaintTargetBackend> Backend = InMakeBackend();
				Backend->BeginTarget(FMeshPaintTargetKey(Scene.Component));
				Backend->ApplyDabs(MakeArrayView(&CenterDab, 1), Brush);
				Backend->Commit(FMeshPaintCommitCompletion());
			}

			const TUniquePtr<IMeshPaintTargetBackend> Backend = InMakeBackend();
			Backend->BeginTarget(FMeshPaintTargetKey(Scene.Component));
			InOutTest.TestEqual(Describe(TEXT("two strokes add up")), SampleCenter(*Backend).B, StartBlue + (1.0f - StartBlue) * 0.75f, 0.01f);
			Backend->Cancel();
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureBackendOpacityTest, "Editor.MeshPainting.Gpu.TextureBackend.Opacity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureBackendOpacityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	Tests::TestStrokeOpacity(*this, TEXT("CPU"), []() -> TUniquePtr<IMeshPaintTargetBackend>
	{
		return UE::MeshPaintingCore::CreateCpuBackend(EMeshPaintStrokeTarget::MeshPaintTexture, UE::MeshPaintingCore::FMeshPaintBackendParams());
	});

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("The GPU part was skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::TestStrokeOpacity(*this, TEXT("GPU"), []() -> TUniquePtr<IMeshPaintTargetBackend>
	{
		return MakeUnique<FTextureGpuBackend>();
	});
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendParityTest, "Editor.MeshPainting.Gpu.TextureBackend.Parity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendParityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	// Soft brush.
	{
		Tests::FTestPaintScene CpuScene;
		Tests::FTestPaintScene GpuScene;
		if (!CpuScene.IsValid() || !GpuScene.IsValid())
		{
			AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return true;
		}
		const FImage StartImage = Tests::GetSourceImage(CpuScene.Texture);
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
		const TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector);

		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, Dabs);
		TestEqual(TEXT("The CPU stroke left the GPU alone"), UMeshPaintGpuSubsystem::GetChecked().GetMemorySize(), (uint64)0);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, Dabs);
		TestTrue(TEXT("The GPU stroke ran on the GPU backend"), UMeshPaintGpuSubsystem::GetChecked().GetMemorySize() > 0);

		const FImage CpuImage = Tests::GetSourceImage(CpuScene.Texture);
		const FImage GpuImage = Tests::GetSourceImage(GpuScene.Texture);
		TestTrue(TEXT("The soft stroke painted something"), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
		TestEqual(TEXT("Soft brush: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
	}

	// Paint and erase in one stroke, overlapping, so the layer color at a texel is a mix of the two.
	{
		Tests::FTestPaintScene CpuScene;
		Tests::FTestPaintScene GpuScene;
		const FImage StartImage = Tests::GetSourceImage(CpuScene.Texture);
		FMeshPaintBrush Brush = Tests::MakeTestBrush(1.0f);
		Brush.Strength = 0.8f;
		Brush.EraseColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
		TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector, 6, 12.0);
		for (int32 DabIndex = 0; DabIndex < Dabs.Num(); ++DabIndex)
		{
			Dabs[DabIndex].bErase = (DabIndex % 2) == 1;
		}

		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, Dabs);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, Dabs);
		const FImage CpuImage = Tests::GetSourceImage(CpuScene.Texture);
		const FImage GpuImage = Tests::GetSourceImage(GpuScene.Texture);
		TestTrue(TEXT("Paint and erase: the stroke painted something"), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
		TestEqual(TEXT("Paint and erase in one stroke: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
	}

	// Hard brush. A texel right at the brush edge can fall on either side with the 16 bit atlas positions.
	{
		Tests::FTestPaintScene CpuScene;
		Tests::FTestPaintScene GpuScene;
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.0f);
		const TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector);

		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, Dabs);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, Dabs);

		const FImage CpuImage = Tests::GetSourceImage(CpuScene.Texture);
		const FImage GpuImage = Tests::GetSourceImage(GpuScene.Texture);
		// A ring two texels wide at the radius of each dab. The plane is 100 units wide.
		const double RadiusInTexels = Brush.Radius * (double)CpuImage.SizeX / 100.0;
		const int32 EdgeBandBudget = FMath::CeilToInt32(2.0 * UE_DOUBLE_PI * RadiusInTexels * 2.0) * Dabs.Num();
		const int32 NumDifferent = Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance);
		TestTrue(FString::Printf(TEXT("Hard brush: differences stay in a thin band at the brush edge (%d texels differ, budget %d)"), NumDifferent, EdgeBandBudget), NumDifferent >= 0 && NumDifferent <= EdgeBandBudget);
	}

	// A component mirrored along Z: the plane now faces -Z.
	{
		const FTransform Mirrored(FQuat::Identity, FVector::ZeroVector, FVector(1.0, 1.0, -1.0));
		Tests::FTestPaintScene CpuScene(Mirrored);
		Tests::FTestPaintScene GpuScene(Mirrored);
		const FImage StartImage = Tests::GetSourceImage(CpuScene.Texture);
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);

		const TArray<FMeshPaintDab> BackDabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector);
		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, BackDabs);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, BackDabs);
		TestEqual(TEXT("Mirrored: the CPU backend skips the back face"), Tests::CountDifferentTexels(Tests::GetSourceImage(CpuScene.Texture), StartImage, 0), 0);
		TestEqual(TEXT("Mirrored: the GPU backend skips the back face"), Tests::CountDifferentTexels(Tests::GetSourceImage(GpuScene.Texture), StartImage, 0), 0);

		const TArray<FMeshPaintDab> FrontDabs = Tests::MakeDabLine(FVector::ZeroVector, -FVector::UpVector);
		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, FrontDabs);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, FrontDabs);
		const FImage CpuImage = Tests::GetSourceImage(CpuScene.Texture);
		const FImage GpuImage = Tests::GetSourceImage(GpuScene.Texture);
		TestTrue(TEXT("Mirrored: the front face is painted"), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
		TestEqual(TEXT("Mirrored: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
	}

	// A component squashed along one of its axes and rotated, so that axis is not aligned with the world.
	{
		// The squashed axis points along the world diagonal, which is where a per axis estimate of the scale is furthest off.
		const FTransform Squashed(FRotator(35.264, 45.0, 0.0).Quaternion(), FVector(100.0, 200.0, 300.0), FVector(0.2, 1.0, 1.0));
		Tests::FTestPaintScene CpuScene(Squashed);
		Tests::FTestPaintScene GpuScene(Squashed);
		const FImage StartImage = Tests::GetSourceImage(CpuScene.Texture);
		// In the component's space the brush is five times longer along the squashed axis, and reaches tiles 40 units from the dab.
		// The plane spans -50 to 50 and a tile is 3.125 units wide, so culling that sized the brush for a per axis scale would
		// drop many of them.
		FMeshPaintBrush Brush = Tests::MakeTestBrush(0.2f);
		Brush.Radius = 9.0f;

		TArray<FMeshPaintDab> Dabs;
		FMeshPaintDab& Dab = Dabs.AddDefaulted_GetRef();
		Dab.Location = Squashed.TransformPosition(FVector(15.0, 12.5, 0.0));
		Dab.Normal = Squashed.GetRotation().GetUpVector();

		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, Dabs);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, Dabs);
		const FImage CpuImage = Tests::GetSourceImage(CpuScene.Texture);
		const FImage GpuImage = Tests::GetSourceImage(GpuScene.Texture);
		TestTrue(TEXT("Squashed and rotated: the stroke painted something"), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
		TestEqual(TEXT("Squashed and rotated: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendFlowTest, "Editor.MeshPainting.Gpu.TextureBackend.Flow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendFlowTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	// Eight dabs a quarter of the radius apart. The two dabs next to the stroke center have it inside their inner radius, so
	// one dab alone gives it Strength times Flow, and the whole stroke at Flow 1 gives it Strength.
	FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
	Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	Brush.Flow = 0.25f;
	const TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector, 8, (double)Brush.Radius * 0.25);

	{
		Tests::FTestPaintScene CpuScene;
		Tests::FTestPaintScene GpuScene;
		if (!CpuScene.IsValid() || !GpuScene.IsValid())
		{
			AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return true;
		}
		const FImage StartImage = Tests::GetSourceImage(CpuScene.Texture);

		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, Dabs);
		BackendChoice.UseGpu(true);
		Tests::RunStroke(GpuScene.Component, Brush, Dabs);

		const FImage CpuImage = Tests::GetSourceImage(CpuScene.Texture);
		const FImage GpuImage = Tests::GetSourceImage(GpuScene.Texture);
		TestTrue(TEXT("Flow 0.25: the stroke painted something"), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
		TestEqual(TEXT("Flow 0.25: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
	}

	{
		Tests::FTestPaintScene Scene;
		const FVector Center = FVector::ZeroVector;
		const auto TestStrokeCenter = [this, &Scene, &Brush, &Dabs, &Center](TCHAR const* InBackendName, IMeshPaintTargetBackend& InOutBackend)
		{
			InOutBackend.BeginTarget(FMeshPaintTargetKey(Scene.Component));
			const float StartBlue = InOutBackend.Sample(MakeArrayView(&Center, 1), 1.0f)[0].Color.B;
			InOutBackend.ApplyDabs(Dabs, Brush);
			const float Blue = InOutBackend.Sample(MakeArrayView(&Center, 1), 1.0f)[0].Color.B;
			InOutBackend.Cancel();

			const float StrengthBlue = StartBlue + (1.0f - StartBlue) * Brush.Strength;
			const float SingleDabBlue = StartBlue + (1.0f - StartBlue) * Brush.Strength * Brush.Flow;
			TestTrue(FString::Printf(TEXT("%s: the stroke center stays below the Strength result (%f, Strength gives %f)"), InBackendName, Blue, StrengthBlue), Blue < StrengthBlue - 0.01f);
			TestTrue(FString::Printf(TEXT("%s: the stroke center builds up above one dab (%f, one dab gives %f)"), InBackendName, Blue, SingleDabBlue), Blue > SingleDabBlue + 0.01f);
		};

		const TUniquePtr<IMeshPaintTargetBackend> CpuBackend = UE::MeshPaintingCore::CreateCpuBackend(EMeshPaintStrokeTarget::MeshPaintTexture, UE::MeshPaintingCore::FMeshPaintBackendParams());
		TestStrokeCenter(TEXT("CPU"), *CpuBackend);
		FTextureGpuBackend GpuBackend;
		TestStrokeCenter(TEXT("GPU"), GpuBackend);
	}

	// Flow 0 adds nothing, so the stroke has nothing to commit and leaves no undo entry.
	{
		FMeshPaintBrush NoFlowBrush = Brush;
		NoFlowBrush.Flow = 0.0f;
		const bool UseGpuValues[] = { false, true };
		for (const bool bUseGpu : UseGpuValues)
		{
			TCHAR const* BackendName = bUseGpu ? TEXT("GPU") : TEXT("CPU");
			Tests::FTestPaintScene Scene;
			const FImage StartImage = Tests::GetSourceImage(Scene.Texture);

			BackendChoice.UseGpu(bUseGpu);
			UMeshComponent* Components[] = { Scene.Component };
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, NoFlowBrush, INVTEXT("Mesh paint test stroke"));
			Stroke.ApplyDabs(Dabs);
			TestEqual(FString::Printf(TEXT("%s: a stroke at Flow 0 paints no component"), BackendName), Stroke.GetPaintedComponents().Num(), 0);
			Stroke.End();
			TestEqual(FString::Printf(TEXT("%s: a stroke at Flow 0 leaves the texture bit exact"), BackendName), Tests::CountDifferentTexels(Tests::GetSourceImage(Scene.Texture), StartImage, 0), 0);
		}
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/**
	 * Checks the culling angle on a backend with a dab on the top face of the box, at its +X edge, that reaches the side face.
	 * The side face is 90 degrees from the dab normal. A non uniform scale makes the transformed texel normals longer or shorter
	 * than 1, and a mirror flips the winding, neither may change which surfaces take paint.
	 */
	static void TestCullingAngle(FAutomationTestBase& InOutTest, TCHAR const* InBackendName, UStaticMeshComponent* InComponent, TFunctionRef<TUniquePtr<IMeshPaintTargetBackend>()> InMakeBackend)
	{
		const FVector Scale = InComponent->GetComponentScale();
		const double TopZ = (double)GBoxHalfSize * FMath::Abs(Scale.Z);
		const FVector SideTexel((double)GBoxHalfSize, 0.0, TopZ - 10.0);
		const FVector TopTexel((double)GBoxHalfSize - 20.0, 0.0, TopZ);

		FMeshPaintBrush Brush;
		Brush.Radius = 30.0f;
		Brush.Strength = 1.0f;
		Brush.Falloff = 0.5f;
		Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);

		FMeshPaintDab Dab;
		Dab.Location = FVector((double)GBoxHalfSize - 10.0, 0.0, TopZ);
		Dab.Normal = FVector::UpVector;

		const auto PaintAndSample = [InComponent, &InMakeBackend, &Brush, &Dab](const float InBackfaceAngle, FVector const& InLocation, FLinearColor& OutStart) -> FLinearColor
		{
			FMeshPaintBrush AngleBrush = Brush;
			AngleBrush.BackfaceAngle = InBackfaceAngle;
			const TUniquePtr<IMeshPaintTargetBackend> Backend = InMakeBackend();
			Backend->BeginTarget(FMeshPaintTargetKey(InComponent));
			OutStart = Backend->Sample(MakeArrayView(&InLocation, 1), 1.0f)[0].Color;
			Backend->ApplyDabs(MakeArrayView(&Dab, 1), AngleBrush);
			const FLinearColor Color = Backend->Sample(MakeArrayView(&InLocation, 1), 1.0f)[0].Color;
			Backend->Cancel();
			return Color;
		};
		const FString Case = FString::Printf(TEXT("%s, scale (%g, %g, %g)"), InBackendName, Scale.X, Scale.Y, Scale.Z);

		FLinearColor Start;
		const FLinearColor SideAt90 = PaintAndSample(90.0f, SideTexel, Start);
		InOutTest.TestTrue(FString::Printf(TEXT("%s: at 90 degrees the side face is unchanged (blue %f, start %f)"), *Case, SideAt90.B, Start.B), SideAt90.Equals(Start, 0.001f));

		const FLinearColor SideAt135 = PaintAndSample(135.0f, SideTexel, Start);
		InOutTest.TestTrue(FString::Printf(TEXT("%s: at 135 degrees the side face is painted (blue %f, start %f)"), *Case, SideAt135.B, Start.B), SideAt135.B > 0.99f);

		const FLinearColor TopAt45 = PaintAndSample(45.0f, TopTexel, Start);
		InOutTest.TestTrue(FString::Printf(TEXT("%s: at 45 degrees the top face is painted (blue %f, start %f)"), *Case, TopAt45.B, Start.B), TopAt45.B > 0.99f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendCullingAngleTest, "Editor.MeshPainting.Gpu.TextureBackend.CullingAngle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendCullingAngleTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	const bool bCanRunGpu = CanRunGpuBackend();
	if (!bCanRunGpu)
	{
		AddInfo(TEXT("The GPU part was skipped, there is no GPU that can run the paint shaders."));
	}

	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeBoxGeometry(Storage);
	UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
	if (!TestNotNull(TEXT("The box mesh was built"), Mesh))
	{
		return false;
	}

	const FVector Scales[] = { FVector::OneVector, FVector(1.0, 1.0, 4.0), FVector(-1.0, 1.0, 1.0) };
	for (FVector const& Scale : Scales)
	{
		UTexture2D* Texture = Tests::MakeTestTexture(FIntPoint(256, 256), [](const int32, const int32) -> FColor
		{
			return FColor(64, 64, 64, 64);
		});
		Tests::FTestPaintScene Scene(Mesh, Texture);
		if (!Scene.IsValid())
		{
			AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return true;
		}
		Scene.Component->SetWorldScale3D(Scale);

		Tests::TestCullingAngle(*this, TEXT("CPU"), Scene.Component, []() -> TUniquePtr<IMeshPaintTargetBackend>
		{
			return UE::MeshPaintingCore::CreateCpuBackend(EMeshPaintStrokeTarget::MeshPaintTexture, UE::MeshPaintingCore::FMeshPaintBackendParams());
		});
		if (bCanRunGpu)
		{
			Tests::TestCullingAngle(*this, TEXT("GPU"), Scene.Component, []() -> TUniquePtr<IMeshPaintTargetBackend>
			{
				return MakeUnique<FTextureGpuBackend>();
			});
		}
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendFloatWorkingFormatTest, "Editor.MeshPainting.Gpu.TextureBackend.FloatWorkingFormat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendFloatWorkingFormatTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}
	if (!RHIIsTypedUAVLoadSupported(PF_A16B16G16R16) || !RHIIsTypedUAVLoadSupported(PF_G16))
	{
		AddInfo(TEXT("Skipped, this GPU paints every source in the float working format, there is no 16 bit one to compare with."));
		return true;
	}

	// GPUs that can't load PF_A16B16G16R16 through an unordered access view, as on Metal, paint 8 bit sources in float.
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();
	ON_SCOPE_EXIT
	{
		UMeshPaintGpuSubsystem::GetChecked().SetWorkingFormatOverrideForTests(PF_Unknown);
		UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	};

	Tests::FTestPaintScene Unorm16Scene;
	Tests::FTestPaintScene Float32Scene;
	if (!Unorm16Scene.IsValid() || !Float32Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}
	const FImage StartImage = Tests::GetSourceImage(Unorm16Scene.Texture);
	FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
	Brush.EraseColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector, 6, 12.0);
	Dabs[3].bErase = true;

	Session.SetWorkingFormatOverrideForTests(PF_A16B16G16R16);
	Tests::RunStroke(Unorm16Scene.Component, Brush, Dabs);
	FGpuWorkingTexture const* Unorm16WorkingTexture = Session.FindWorkingTexture(Unorm16Scene.Texture);
	TestTrue(TEXT("The first stroke painted in the 16 bit working format"), Unorm16WorkingTexture != nullptr && Unorm16WorkingTexture->Format == PF_A16B16G16R16);

	Session.SetWorkingFormatOverrideForTests(PF_A32B32G32R32F);
	Tests::RunStroke(Float32Scene.Component, Brush, Dabs);
	FGpuWorkingTexture const* Float32WorkingTexture = Session.FindWorkingTexture(Float32Scene.Texture);
	TestTrue(TEXT("The second stroke painted an 8 bit source in the float working format"), Float32WorkingTexture != nullptr && Float32WorkingTexture->Format == PF_A32B32G32R32F);

	const FImage Unorm16Image = Tests::GetSourceImage(Unorm16Scene.Texture);
	const FImage Float32Image = Tests::GetSourceImage(Float32Scene.Texture);
	TestTrue(TEXT("The stroke painted something"), Tests::CountDifferentTexels(Unorm16Image, StartImage, Tests::ParityTolerance) > 0);
	TestEqual(TEXT("The float working format commits the same image as the 16 bit one"), Tests::CountDifferentTexels(Unorm16Image, Float32Image, Tests::ParityTolerance), 0);
	TestEqual(TEXT("The float working copy holds what the source now holds"), Float32Scene.CountWorkingTexelsDifferentFromSource(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendStrokeMemoryTest, "Editor.MeshPainting.Gpu.TextureBackend.StrokeMemory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendStrokeMemoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Subsystem = UMeshPaintGpuSubsystem::GetChecked();
	Subsystem.ReleaseAll();

	Tests::FTestPaintScene Scene;
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	const auto SampleAt = [](FTextureGpuBackend const& InBackend, FVector const& InLocation) -> FLinearColor
	{
		return InBackend.Sample(MakeArrayView(&InLocation, 1), 1.0f)[0].Color;
	};

	FMeshPaintBrush Brush;
	Brush.Radius = 10.0f;
	Brush.Strength = 1.0f;
	Brush.Falloff = 0.5f;
	Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	Brush.EraseColor = FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);

	// The three dabs don't overlap. The plane is 100 units wide.
	const FVector FirstLocation(-25.0, 0.0, 0.0);
	const FVector SecondLocation(0.0, 0.0, 0.0);
	const FVector EraseLocation(25.0, 0.0, 0.0);
	FMeshPaintDab Dab;
	Dab.Normal = FVector::UpVector;

	FTextureGpuBackend Backend;
	if (!TestTrue(TEXT("Static mesh component is accepted"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
	{
		return false;
	}
	FGpuWorkingTexture const* WorkingTexture = Subsystem.FindWorkingTexture(Scene.Texture);
	if (!TestNotNull(TEXT("The target has a working texture"), WorkingTexture))
	{
		return false;
	}
	const float StartAlpha = SampleAt(Backend, FirstLocation).A;
	const uint64 NumTexels = (uint64)WorkingTexture->Size.X * (uint64)WorkingTexture->Size.Y;
	const uint64 ColorBytes = (uint64)GPixelFormats[WorkingTexture->Format].BlockBytes;
	const uint64 MaskBytes = (uint64)GPixelFormats[GetLayerMaskFormat(WorkingTexture->Format)].BlockBytes;
	TestEqual(TEXT("A stroke holds no textures before its first dab"), Backend.GetStrokeMemorySize(), (uint64)0);

	Dab.Location = FirstLocation;
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	TestEqual(TEXT("A first dab makes the start copy and the mask, and no layer color"), Backend.GetStrokeMemorySize(), NumTexels * (ColorBytes + MaskBytes));

	Dab.Location = SecondLocation;
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	TestEqual(TEXT("A second dab of the same color adds nothing"), Backend.GetStrokeMemorySize(), NumTexels * (ColorBytes + MaskBytes));

	Dab.Location = EraseLocation;
	Dab.bErase = true;
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	TestEqual(TEXT("A dab of another color adds the layer color"), Backend.GetStrokeMemorySize(), NumTexels * (ColorBytes * 2 + MaskBytes));

	// The layer color starts when the third dab arrives. What the first two painted must keep their color.
	TestTrue(TEXT("The first dab keeps the paint color"), SampleAt(Backend, FirstLocation).Equals(FLinearColor(0.0f, 0.0f, 1.0f, StartAlpha), 0.01f));
	TestTrue(TEXT("The second dab keeps the paint color"), SampleAt(Backend, SecondLocation).Equals(FLinearColor(0.0f, 0.0f, 1.0f, StartAlpha), 0.01f));
	TestTrue(TEXT("The third dab has the erase color"), SampleAt(Backend, EraseLocation).Equals(FLinearColor(1.0f, 0.0f, 0.0f, StartAlpha), 0.01f));

	// A weaker dab over the erased spot can't raise the mask, so the layer keeps its color.
	Dab.bErase = false;
	Brush.Strength = 0.5f;
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	TestTrue(TEXT("A dab below the mask of the layer leaves its color alone"), SampleAt(Backend, EraseLocation).Equals(FLinearColor(1.0f, 0.0f, 0.0f, StartAlpha), 0.01f));

	Backend.Cancel();
	TestEqual(TEXT("A cancelled stroke holds no textures"), Backend.GetStrokeMemorySize(), (uint64)0);
	Subsystem.ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendFaintDabTest, "Editor.MeshPainting.Gpu.TextureBackend.FaintDabKept", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendFaintDabTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	// A float working texture holds paint far fainter than a step of a 16 bit mask. Each pass composes the texture again
	// from the stored mask, so the mask has to hold it too.
	UMeshPaintGpuSubsystem& Subsystem = UMeshPaintGpuSubsystem::GetChecked();
	Subsystem.ReleaseAll();
	Subsystem.SetWorkingFormatOverrideForTests(PF_A32B32G32R32F);
	ON_SCOPE_EXIT
	{
		UMeshPaintGpuSubsystem::GetChecked().SetWorkingFormatOverrideForTests(PF_Unknown);
		UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	};

	Tests::FTestPaintScene Scene;
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	const FVector Center = FVector::ZeroVector;
	const auto SampleCenter = [&Center](FTextureGpuBackend const& InBackend) -> FLinearColor
	{
		return InBackend.Sample(MakeArrayView(&Center, 1), 1.0f)[0].Color;
	};

	FMeshPaintBrush Brush;
	Brush.Radius = 20.0f;
	Brush.Falloff = 0.0f;
	Brush.bWriteAlpha = true;
	Brush.PaintColor = FLinearColor(8.0f, 8.0f, 8.0f, 8.0f);
	FMeshPaintDab Dab;
	Dab.Location = Center;
	Dab.Normal = FVector::UpVector;

	FTextureGpuBackend Backend;
	if (!TestTrue(TEXT("Static mesh component is accepted"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
	{
		return false;
	}
	const FLinearColor Start = SampleCenter(Backend);

	// Below half a step of a 16 bit mask.
	Brush.Strength = 4.0e-6f;
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	const FLinearColor AfterFaintDab = SampleCenter(Backend);
	TestTrue(TEXT("The faint dab changed the float working texture"), AfterFaintDab.R > Start.R);

	// A fainter dab on the same texels can't raise the mask. The pass still writes them again, from the stored mask.
	Brush.Strength = 1.0e-6f;
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	const FLinearColor AfterSecondPass = SampleCenter(Backend);
	TestTrue(FString::Printf(TEXT("A later pass on the texel keeps the paint of the faint dab (start %.9g, after the faint dab %.9g, after the later pass %.9g)"), Start.R, AfterFaintDab.R, AfterSecondPass.R), AfterSecondPass.R == AfterFaintDab.R);

	Backend.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendTargetsTest, "Editor.MeshPainting.Gpu.TextureBackend.Targets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendTargetsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	UMeshPaintGpuSubsystem& GpuSession = UMeshPaintGpuSubsystem::GetChecked();
	GpuSession.ReleaseAll();

	FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
	Brush.Radius = 200.0f;
	Brush.bOnlyFrontFacing = false;
	const TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(FVector::ZeroVector, FVector::UpVector, 1);

	// A subclass that changes nothing about the geometry paints on the GPU.
	{
		Tests::FTestPaintScene Scene(FTransform::Identity, UMeshPaintTestStaticMeshComponent::StaticClass());
		if (!Scene.IsValid())
		{
			AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return true;
		}
		const FGuid IdBefore = Scene.Texture->GetPartial<FTextureBuildData>().Source.GetId();
		Tests::RunStroke(Scene.Component, Brush, Dabs);
		TestTrue(TEXT("A static mesh component subclass is painted"), Scene.Texture->GetPartial<FTextureBuildData>().Source.GetId() != IdBefore);
		TestNotNull(TEXT("A static mesh component subclass is painted on the GPU"), GpuSession.FindWorkingTexture(Scene.Texture));
	}
	GpuSession.ReleaseAll();

	// A spline mesh deforms its geometry, so it stays on the CPU. It shares the stroke with a component on the GPU.
	{
		Tests::FTestPaintScene SplineScene(FTransform::Identity, USplineMeshComponent::StaticClass());
		Tests::FTestPaintScene PlainScene;
		if (!SplineScene.IsValid() || !PlainScene.IsValid())
		{
			AddInfo(TEXT("The spline checks were skipped, the test scene could not be set up."));
			return true;
		}
		const FGuid SplineIdBefore = SplineScene.Texture->GetPartial<FTextureBuildData>().Source.GetId();
		const FGuid PlainIdBefore = PlainScene.Texture->GetPartial<FTextureBuildData>().Source.GetId();
		{
			UMeshComponent* Components[] = { SplineScene.Component, PlainScene.Component };
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"));
			Stroke.ApplyDabs(Dabs);
			TestEqual(TEXT("Both components of a mixed stroke are painted"), Stroke.GetPaintedComponents().Num(), 2);
			Stroke.End();
		}
		TestTrue(TEXT("The spline mesh is painted"), SplineScene.Texture->GetPartial<FTextureBuildData>().Source.GetId() != SplineIdBefore);
		TestNull(TEXT("The spline mesh is painted on the CPU"), GpuSession.FindWorkingTexture(SplineScene.Texture));
		TestTrue(TEXT("The plain component of a mixed stroke is painted"), PlainScene.Texture->GetPartial<FTextureBuildData>().Source.GetId() != PlainIdBefore);
		TestNotNull(TEXT("The plain component of a mixed stroke is painted on the GPU"), GpuSession.FindWorkingTexture(PlainScene.Texture));
	}

	GpuSession.ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendLifecycleTest, "Editor.MeshPainting.Gpu.TextureBackend.Lifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	Tests::FTestPaintScene CpuScene;
	Tests::FTestPaintScene GpuScene;
	if (!CpuScene.IsValid() || !GpuScene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	const FImage StartImage = Tests::GetSourceImage(GpuScene.Texture);
	const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
	const TArray<FMeshPaintDab> DabsA = Tests::MakeDabLine(FVector(0.0, -20.0, 0.0), FVector::UpVector);
	const TArray<FMeshPaintDab> DabsB = Tests::MakeDabLine(FVector(0.0, 15.0, 0.0), FVector::UpVector);
	BackendChoice.UseGpu(true);

	// A stroke that misses.
	{
		const FGuid IdBefore = GpuScene.Texture->GetPartial<FTextureBuildData>().Source.GetId();
		Tests::RunStroke(GpuScene.Component, Brush, Tests::MakeDabLine(FVector(5000.0, 0.0, 0.0), FVector::UpVector));
		TestTrue(TEXT("A stroke that paints nothing leaves the texture untouched"), GpuScene.Texture->GetPartial<FTextureBuildData>().Source.GetId() == IdBefore);
	}

	// A stroke that reaches the mesh but only sees its back.
	{
		const FGuid IdBefore = GpuScene.Texture->GetPartial<FTextureBuildData>().Source.GetId();
		Tests::RunStroke(GpuScene.Component, Brush, Tests::MakeDabLine(FVector::ZeroVector, -FVector::UpVector));
		TestTrue(TEXT("A stroke that reaches the mesh is committed, even on back faces"), GpuScene.Texture->GetPartial<FTextureBuildData>().Source.GetId() != IdBefore);
	}

	// Cancel.
	{
		const bool bCancel = true;
		Tests::RunStroke(GpuScene.Component, Brush, DabsA, bCancel);
		TestEqual(TEXT("Cancel leaves the source unchanged"), Tests::CountDifferentTexels(Tests::GetSourceImage(GpuScene.Texture), StartImage, 0), 0);

		// Cancelling puts the GPU copy back as it was, so the next stroke doesn't pay for an upload.
		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
		FGpuWorkingTexture* WorkingTexture = Session.FindWorkingTexture(GpuScene.Texture);
		if (TestNotNull(TEXT("The working texture is kept after a cancel"), WorkingTexture))
		{
			TestFalse(TEXT("A cancelled stroke leaves the GPU copy usable"), WorkingTexture->bStale);

			FImage SourceImage;
			ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
			EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
			UE::MeshPaintingCore::Private::DecodeTextureSource(GpuScene.Texture, SourceImage, SourceFormat, SourceGammaSpace);
			const TArray<FLinearColor> WorkingTexels = Session.ReadRect(*WorkingTexture, FIntRect(FIntPoint::ZeroValue, WorkingTexture->Size));
			const TArrayView64<FLinearColor> SourceTexels = SourceImage.AsRGBA32F();
			int32 NumDifferent = WorkingTexels.Num() == SourceTexels.Num() ? 0 : -1;
			for (int32 TexelIndex = 0; NumDifferent >= 0 && TexelIndex < WorkingTexels.Num(); ++TexelIndex)
			{
				if (!WorkingTexels[TexelIndex].Equals(SourceTexels[TexelIndex], 1.e-3f))
				{
					++NumDifferent;
				}
			}
			TestEqual(TEXT("After a cancel the GPU copy holds the texture again"), NumDifferent, 0);
		}
	}

	// Stroke A, then the texture goes back to its old content behind the backend's back (what an undo does), then stroke B.
	// The paint of A must be gone, including from what the GPU kept. This also checks a stroke right after a cancelled one.
	{
		Tests::RunStroke(GpuScene.Component, Brush, DabsA);
		TestTrue(TEXT("Stroke A painted"), Tests::CountDifferentTexels(Tests::GetSourceImage(GpuScene.Texture), StartImage, Tests::ParityTolerance) > 0);
		GpuScene.Texture->PreEditChange(nullptr);
		GpuScene.Texture->GetPartial<FTextureBuildData>().Source.Init(FImageView(StartImage));
		GpuScene.Texture->PostEditChange();
		Tests::RunStroke(GpuScene.Component, Brush, DabsB);

		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, DabsB);
		BackendChoice.UseGpu(true);

		TestEqual(TEXT("A stroke after the texture was restored starts from the restored content"),
			Tests::CountDifferentTexels(Tests::GetSourceImage(CpuScene.Texture), Tests::GetSourceImage(GpuScene.Texture), Tests::ParityTolerance), 0);
	}

	// A second stroke on top, with nothing changing the texture in between.
	{
		Tests::RunStroke(GpuScene.Component, Brush, DabsA);
		BackendChoice.UseGpu(false);
		Tests::RunStroke(CpuScene.Component, Brush, DabsA);
		BackendChoice.UseGpu(true);

		TestEqual(TEXT("Consecutive strokes match the CPU backend"),
			Tests::CountDifferentTexels(Tests::GetSourceImage(CpuScene.Texture), Tests::GetSourceImage(GpuScene.Texture), Tests::ParityTolerance), 0);
	}

	// Something else rewrites the texture while a stroke is open. Whatever the stroke commits, what the GPU keeps for the
	// next stroke has to match the texture.
	{
		{
			UMeshComponent* Components[] = { GpuScene.Component };
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"));
			Stroke.ApplyDabs(DabsA);

			FImage OtherImage = StartImage;
			for (FColor& Texel : OtherImage.AsBGRA8())
			{
				Texel = FColor(200, 10, 10, 255);
			}
			GpuScene.Texture->PreEditChange(nullptr);
			GpuScene.Texture->GetPartial<FTextureBuildData>().Source.Init(FImageView(OtherImage));
			GpuScene.Texture->PostEditChange();

			Stroke.End();
		}

		FImage SourceImage;
		ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
		EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
		UE::MeshPaintingCore::Private::DecodeTextureSource(GpuScene.Texture, SourceImage, SourceFormat, SourceGammaSpace);

		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
		FGpuWorkingTexture* WorkingTexture = Session.AcquireWorkingTexture(GpuScene.Texture);
		if (TestNotNull(TEXT("The working texture is available after the stroke"), WorkingTexture))
		{
			const TArray<FLinearColor> WorkingTexels = Session.ReadRect(*WorkingTexture, FIntRect(FIntPoint::ZeroValue, WorkingTexture->Size));
			const TArrayView64<FLinearColor> SourceTexels = SourceImage.AsRGBA32F();
			int32 NumDifferent = WorkingTexels.Num() == SourceTexels.Num() ? 0 : -1;
			for (int32 TexelIndex = 0; NumDifferent >= 0 && TexelIndex < WorkingTexels.Num(); ++TexelIndex)
			{
				if (!WorkingTexels[TexelIndex].Equals(SourceTexels[TexelIndex], 1.e-3f))
				{
					++NumDifferent;
				}
			}
			TestEqual(TEXT("After an edit during a stroke, the GPU copy matches the texture"), NumDifferent, 0);
			Session.ReleaseWorkingTexture(WorkingTexture);
		}
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/** A texel value that differs from its neighbours in every channel, so a texel written from the wrong place shows. */
	static FColor GetPatternTexel(const int32 InX, const int32 InY)
	{
		return FColor((uint8)InX, (uint8)InY, (uint8)((InX ^ InY) * 37), (uint8)(255 - ((InX + 3 * InY) & 127)));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendUntouchedTexelsTest, "Editor.MeshPainting.Gpu.TextureBackend.UntouchedTexelsStayExact", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendUntouchedTexelsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();

	const FIntPoint Size(256, 256);
	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(Size, 4.0f, 2.0f, Storage);
	UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
	UTexture2D* PatternTexture = Tests::MakeTestTexture(Size, &Tests::GetPatternTexel);
	Tests::FTestPaintScene Scene(Mesh, PatternTexture);
	if (!TestNotNull(TEXT("The fragmented mesh was built"), Mesh) || !Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	// One quad in the middle of the grid. A tile of the texture holds parts of quads that are far from it on the surface.
	constexpr int32 Quad = 4 * Tests::GFragmentedQuadsPerSide + 3;
	const FVector QuadCenter((Quad % Tests::GFragmentedQuadsPerSide + 0.5) * Tests::GFragmentedQuadSize, (Quad / Tests::GFragmentedQuadsPerSide + 0.5) * Tests::GFragmentedQuadSize, 0.0);
	FVector2f QuadCenterUV = FVector2f::ZeroVector;
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		QuadCenterUV += Storage.UVs[Quad * 4 + Corner] * 0.25f;
	}
	const FIntPoint QuadTexel(FMath::FloorToInt32(QuadCenterUV.X * Size.X), FMath::FloorToInt32(QuadCenterUV.Y * Size.Y));

	const FMeshPaintBrush Brush = Tests::MakeHardBrush(0.3f * Tests::GFragmentedQuadSize);
	FMeshPaintDab Dab;
	Dab.Location = QuadCenter;
	Dab.Normal = FVector::UpVector;

	// The texels the dab can paint: those whose surface point is inside the bounds of the brush, read from the same atlas the
	// backend bakes. The component has an identity transform. The pass runs on many more texels, whole pages of them.
	const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(Geometry, Size);
	if (!TestTrue(TEXT("The fragmented atlas was baked"), Atlas.IsValid()))
	{
		return false;
	}
	const TArray<FLinearColor> AtlasTexels = ReadTexture(Atlas->GetPositionTexture());
	if (!TestEqual(TEXT("The fragmented atlas was read back"), AtlasTexels.Num(), Size.X * Size.Y))
	{
		return false;
	}
	const float CullRadius = (float)(UE::MeshPaintingCore::GetBrushBoundsRadius(UE::MeshPaintingCore::MakeBrushFalloff(Brush)) * 1.01);
	const FBox3f AtlasBounds = Atlas->GetLocalBounds();
	TBitArray<> ReachedTexels(false, Size.X * Size.Y);
	for (int32 TexelIndex = 0; TexelIndex < AtlasTexels.Num(); ++TexelIndex)
	{
		FLinearColor const& AtlasTexel = AtlasTexels[TexelIndex];
		const FVector3f Position = AtlasBounds.Min + FVector3f(AtlasTexel.R, AtlasTexel.G, AtlasTexel.B) * (AtlasBounds.Max - AtlasBounds.Min);
		ReachedTexels[TexelIndex] = AtlasTexel.A > 0.0f && FVector3f::Dist(Position, FVector3f(QuadCenter)) <= CullRadius;
	}
	TestTrue(TEXT("The dab reaches texels"), ReachedTexels.Contains(true));
	const auto IsInReach = [&ReachedTexels, Size](const int32 InX, const int32 InY) -> bool
	{
		return ReachedTexels[InY * Size.X + InX];
	};

	FTextureGpuBackend Backend;
	if (!TestTrue(TEXT("The fragmented mesh is painted on the GPU"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
	{
		return false;
	}
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);

	// The working texture holds 8 bit values exactly, so a texel the pass didn't paint reads back as its pattern value.
	FGpuWorkingTexture const* WorkingTexture = Session.FindWorkingTexture(PatternTexture);
	if (TestNotNull(TEXT("The pattern texture has a working texture"), WorkingTexture))
	{
		const TArray<FLinearColor> WorkingTexels = Session.ReadRect(*WorkingTexture, FIntRect(FIntPoint::ZeroValue, Size));
		if (TestEqual(TEXT("The working texture was read back"), WorkingTexels.Num(), Size.X * Size.Y))
		{
			int32 NumDifferent = 0;
			for (int32 Y = 0; Y < Size.Y; ++Y)
			{
				for (int32 X = 0; X < Size.X; ++X)
				{
					if (!IsInReach(X, Y) && !WorkingTexels[Y * Size.X + X].Equals(Tests::GetPatternTexel(X, Y).ReinterpretAsLinear(), 1.e-6f))
					{
						++NumDifferent;
					}
				}
			}
			TestEqual(TEXT("During the stroke, every working texel out of reach of the dab is the pattern"), NumDifferent, 0);
		}
	}

	Backend.Commit(FMeshPaintCommitCompletion());

	const FImage Image = Tests::GetSourceImage(PatternTexture);
	if (!TestTrue(TEXT("The committed source is 8 bit BGRA of the same size"), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == Size.X && Image.SizeY == Size.Y))
	{
		return false;
	}
	const TArrayView64<const FColor> Texels = Image.AsBGRA8();
	int32 NumOutside = 0;
	int32 NumDifferent = 0;
	for (int32 Y = 0; Y < Size.Y; ++Y)
	{
		for (int32 X = 0; X < Size.X; ++X)
		{
			if (IsInReach(X, Y))
			{
				continue;
			}
			++NumOutside;
			if (Texels[(int64)Y * Size.X + X] != Tests::GetPatternTexel(X, Y))
			{
				++NumDifferent;
			}
		}
	}
	TestTrue(TEXT("Most texels are out of reach of the dab"), NumOutside > Size.X * Size.Y / 2);
	TestEqual(TEXT("After commit, every texel out of reach of the dab is the pattern, bit for bit"), NumDifferent, 0);
	// The island is 4 texels wide, 2.5 units each, and its centre is a texel corner. The 2 x 2 texels around it are 1.77 units
	// from the dab, inside the brush. The brush doesn't write alpha by default, so a painted texel keeps the alpha of the pattern.
	int32 NumQuadUnpainted = 0;
	for (int32 OffsetY = -1; OffsetY <= 0; ++OffsetY)
	{
		for (int32 OffsetX = -1; OffsetX <= 0; ++OffsetX)
		{
			const int32 X = QuadTexel.X + OffsetX;
			const int32 Y = QuadTexel.Y + OffsetY;
			if (!Tests::IsNearColor(Texels[(int64)Y * Size.X + X], FColor(255, 0, 0, Tests::GetPatternTexel(X, Y).A), 1))
			{
				++NumQuadUnpainted;
			}
		}
	}
	TestEqual(TEXT("The four texels of the quad under the dab are painted"), NumQuadUnpainted, 0);

	Session.ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendNonMultipleOfTileSizeTest, "Editor.MeshPainting.Gpu.TextureBackend.NonMultipleOfTileSize", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendNonMultipleOfTileSizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	// Mesh paint textures are square powers of two, so the plane is given a plain texture of the odd size directly.
	const FIntPoint Size(100, 60);
	const FColor StartColor(64, 64, 64, 255);
	UTexture2D* OddTexture = Tests::MakeTestTexture(Size, [&StartColor](const int32 InX, const int32 InY) -> FColor
	{
		return StartColor;
	});
	Tests::FTestPaintScene Scene(nullptr, OddTexture);
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	// The plane spans -50 to 50, so a dab at its center with this radius covers all of it, the last partial tiles included.
	const FMeshPaintBrush Brush = Tests::MakeHardBrush(100.0f);
	FMeshPaintDab Dab;
	Dab.Location = FVector::ZeroVector;
	Dab.Normal = FVector::UpVector;

	const FGuid IdBefore = OddTexture->GetPartial<FTextureBuildData>().Source.GetId();
	{
		FTextureGpuBackend Backend;
		if (!TestTrue(TEXT("The plane is painted on the GPU"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
		{
			return false;
		}
		Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
		Backend.Commit(FMeshPaintCommitCompletion());
	}
	TestTrue(TEXT("The stroke committed"), OddTexture->GetPartial<FTextureBuildData>().Source.GetId() != IdBefore);

	const FImage Image = Tests::GetSourceImage(OddTexture);
	if (!TestTrue(TEXT("The committed source keeps its size"), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == Size.X && Image.SizeY == Size.Y))
	{
		return false;
	}
	const TArrayView64<const FColor> Texels = Image.AsBGRA8();
	const FColor Painted(255, 0, 0, 255);
	TestTrue(TEXT("The first texel is painted"), Tests::IsNearColor(Texels[0], Painted, 1));
	TestTrue(TEXT("The corner texel (99, 59) is painted"), Tests::IsNearColor(Texels[(int64)(Size.Y - 1) * Size.X + (Size.X - 1)], Painted, 1));

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendMoreTilesThanOnePassTest, "Editor.MeshPainting.Gpu.TextureBackend.MoreTilesThanOnePass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendMoreTilesThanOnePassTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	const FIntPoint Size(2048, 2048);
	// A pass takes at most 32,768 tiles.
	TestTrue(TEXT("The texture has more tiles than one pass takes"), FMath::DivideAndRoundUp(Size.X, GAtlasTileSize) * FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize) > 32768);

	const FColor StartColor(64, 64, 64, 255);
	UTexture2D* LargeTexture = Tests::MakeTestTexture(Size, [&StartColor](const int32 InX, const int32 InY) -> FColor
	{
		return StartColor;
	});
	Tests::FTestPaintScene Scene(nullptr, LargeTexture);
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	// Larger than the plane, which covers the whole UV square, so every texel is reachable and every tile is dispatched.
	const FMeshPaintBrush Brush = Tests::MakeHardBrush(100.0f);
	FMeshPaintDab Dab;
	Dab.Location = FVector::ZeroVector;
	Dab.Normal = FVector::UpVector;

	{
		FTextureGpuBackend Backend;
		if (!TestTrue(TEXT("The plane is painted on the GPU"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
		{
			return false;
		}
		Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
		Backend.Commit(FMeshPaintCommitCompletion());
	}

	const FImage Image = Tests::GetSourceImage(LargeTexture);
	if (!TestTrue(TEXT("The committed source keeps its size"), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == Size.X && Image.SizeY == Size.Y))
	{
		return false;
	}
	const FColor Painted(255, 0, 0, 255);
	int32 NumUnpainted = 0;
	for (FColor const& Texel : Image.AsBGRA8())
	{
		if (!Tests::IsNearColor(Texel, Painted, 1))
		{
			++NumUnpainted;
		}
	}
	TestEqual(TEXT("Every reachable texel is painted"), NumUnpainted, 0);

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/** Dabs along X that erase, so they paint the erase color of the brush. */
	static TArray<FMeshPaintDab> MakeEraseDabLine(FVector const& InCenter, const int32 InNumDabs, const double InSpacing)
	{
		TArray<FMeshPaintDab> Dabs = MakeDabLine(InCenter, FVector::UpVector, InNumDabs, InSpacing);
		for (FMeshPaintDab& Dab : Dabs)
		{
			Dab.bErase = true;
		}
		return Dabs;
	}

	/**
	 * Paints dabs A then dabs B in one stroke on the GPU backend, once in one ApplyDabs call and once in two, and checks both give
	 * the same texture. A and B have different colors and overlap partly. In the overlap the stroke layer that A leaves decides
	 * what B adds, so the test also checks that there the result differs from B painted alone: a batch that read a stale or empty
	 * layer would then paint something else.
	 */
	static void TestDabsSplitInTwo(FAutomationTestBase& InOutTest, TConstArrayView<FMeshPaintDab> InDabsA, TConstArrayView<FMeshPaintDab> InDabsB)
	{
		FScopedBackendChoice BackendChoice;
		BackendChoice.UseGpu(true);
		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
		Session.ReleaseAll();

		FTestPaintScene OneCallScene;
		FTestPaintScene TwoCallsScene;
		FTestPaintScene OnlyAScene;
		FTestPaintScene OnlyBScene;
		if (!OneCallScene.IsValid() || !TwoCallsScene.IsValid() || !OnlyAScene.IsValid() || !OnlyBScene.IsValid())
		{
			InOutTest.AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return;
		}
		const FImage StartImage = GetSourceImage(OneCallScene.Texture);
		FMeshPaintBrush Brush = MakeTestBrush(0.5f);
		Brush.EraseColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);

		TArray<FMeshPaintDab> AllDabs(InDabsA.GetData(), InDabsA.Num());
		AllDabs.Append(InDabsB.GetData(), InDabsB.Num());
		RunStroke(OneCallScene.Component, Brush, AllDabs);
		{
			UMeshComponent* Components[] = { TwoCallsScene.Component };
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"));
			Stroke.ApplyDabs(InDabsA);
			Stroke.ApplyDabs(InDabsB);
			Stroke.End();
		}
		InOutTest.TestNotNull(TEXT("The strokes ran on the GPU backend"), Session.FindWorkingTexture(TwoCallsScene.Texture));
		RunStroke(OnlyAScene.Component, Brush, InDabsA);
		RunStroke(OnlyBScene.Component, Brush, InDabsB);

		const FImage OneCallImage = GetSourceImage(OneCallScene.Texture);
		const FImage TwoCallsImage = GetSourceImage(TwoCallsScene.Texture);
		const FImage OnlyAImage = GetSourceImage(OnlyAScene.Texture);
		const FImage OnlyBImage = GetSourceImage(OnlyBScene.Texture);
		if (!InOutTest.TestTrue(TEXT("The images can be compared"), CountDifferentTexels(OneCallImage, StartImage, 0) >= 0
			&& CountDifferentTexels(TwoCallsImage, StartImage, 0) >= 0 && CountDifferentTexels(OnlyAImage, StartImage, 0) >= 0 && CountDifferentTexels(OnlyBImage, StartImage, 0) >= 0))
		{
			return;
		}

		const TArrayView64<const FColor> StartTexels = StartImage.AsBGRA8();
		const TArrayView64<const FColor> OneCallTexels = OneCallImage.AsBGRA8();
		const TArrayView64<const FColor> OnlyATexels = OnlyAImage.AsBGRA8();
		const TArrayView64<const FColor> OnlyBTexels = OnlyBImage.AsBGRA8();
		int32 NumOverlap = 0;
		int32 NumOverlapUnlikeOnlyB = 0;
		for (int64 TexelIndex = 0; TexelIndex < StartTexels.Num(); ++TexelIndex)
		{
			if (IsNearColor(OnlyATexels[TexelIndex], StartTexels[TexelIndex], ParityTolerance) || IsNearColor(OnlyBTexels[TexelIndex], StartTexels[TexelIndex], ParityTolerance))
			{
				continue;
			}
			++NumOverlap;
			if (!IsNearColor(OneCallTexels[TexelIndex], OnlyBTexels[TexelIndex], ParityTolerance))
			{
				++NumOverlapUnlikeOnlyB;
			}
		}
		InOutTest.TestTrue(TEXT("Dabs A and B overlap"), NumOverlap > 0);
		InOutTest.TestTrue(FString::Printf(TEXT("In the overlap, B painted after A differs from B alone (%d of %d texels)"), NumOverlapUnlikeOnlyB, NumOverlap), NumOverlapUnlikeOnlyB > 0);
		InOutTest.TestEqual(TEXT("A and B in two calls paint the same as in one call"), CountDifferentTexels(OneCallImage, TwoCallsImage, ParityTolerance), 0);

		Session.ReleaseAll();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendSecondDabBatchTest, "Editor.MeshPainting.Gpu.TextureBackend.SecondDabBatchSeesTheFirst", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendSecondDabBatchTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	// Each call is one render graph, so the second one reads the stroke layer the first one left.
	const TArray<FMeshPaintDab> DabsA = Tests::MakeDabLine(FVector(0.0, -10.0, 0.0), FVector::UpVector);
	const TArray<FMeshPaintDab> DabsB = Tests::MakeEraseDabLine(FVector(0.0, 10.0, 0.0), 5, 10.0);
	Tests::TestDabsSplitInTwo(*this, DabsA, DabsB);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendManyDabsTest, "Editor.MeshPainting.Gpu.TextureBackend.ManyDabsOnTheSameTexels", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendManyDabsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	// A pass takes 64 dabs, so in one call A and B are two passes of one render graph, which must see each other's writes.
	const TArray<FMeshPaintDab> DabsA = Tests::MakeDabLine(FVector(0.0, -10.0, 0.0), FVector::UpVector, 64, 0.6);
	const TArray<FMeshPaintDab> DabsB = Tests::MakeEraseDabLine(FVector(0.0, 10.0, 0.0), 16, 2.4);
	Tests::TestDabsSplitInTwo(*this, DabsA, DabsB);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendCancelRestoresExactlyTest, "Editor.MeshPainting.Gpu.TextureBackend.CancelRestoresExactly", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendCancelRestoresExactlyTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();

	// A cancel restores only the texels of the tiles the stroke dirtied. On a fragmented layout those tiles are scattered, and a
	// per texel pattern shows any texel restored from the wrong place.
	const FIntPoint Size(256, 256);
	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(Size, 4.0f, 2.0f, Storage);
	UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
	UTexture2D* CancelledTexture = Tests::MakeTestTexture(Size, &Tests::GetPatternTexel);
	UTexture2D* FreshTexture = Tests::MakeTestTexture(Size, &Tests::GetPatternTexel);
	Tests::FTestPaintScene CancelledScene(Mesh, CancelledTexture);
	Tests::FTestPaintScene FreshScene(Mesh, FreshTexture);
	if (!TestNotNull(TEXT("The fragmented mesh was built"), Mesh) || !CancelledScene.IsValid() || !FreshScene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}

	const FImage StartImage = Tests::GetSourceImage(CancelledTexture);
	// At half strength a dab painted over its own paint gives another color, so a stroke made after a cancel that left the
	// working texture painted commits something else than the same stroke on a fresh texture.
	FMeshPaintBrush Brush = Tests::MakeHardBrush(1.5f * Tests::GFragmentedQuadSize);
	Brush.Strength = 0.5f;
	FMeshPaintDab Dab;
	Dab.Location = FVector(3.5 * Tests::GFragmentedQuadSize, 4.5 * Tests::GFragmentedQuadSize, 0.0);
	Dab.Normal = FVector::UpVector;

	{
		FTextureGpuBackend Backend;
		if (!TestTrue(TEXT("The fragmented mesh is painted on the GPU"), Backend.BeginTarget(FMeshPaintTargetKey(CancelledScene.Component))))
		{
			return false;
		}
		Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
		TestTrue(TEXT("The dab painted the working texture before the cancel"), CancelledScene.CountWorkingTexelsDifferentFromSource() > 0);
		Backend.Cancel();
	}
	// The session keeps the working texture after the stroke, and the next stroke paints it as it is, without a new upload.
	TestNotNull(TEXT("The working texture is kept after the cancel"), Session.FindWorkingTexture(CancelledTexture));
	TestEqual(TEXT("Cancel restores every texel of the working texture"), CancelledScene.CountWorkingTexelsDifferentFromSource(), 0);
	TestEqual(TEXT("Cancel leaves the source unchanged, bit for bit"), Tests::CountDifferentTexels(Tests::GetSourceImage(CancelledTexture), StartImage, 0), 0);

	// The same stroke again, committed, on the cancelled texture and on a texture no stroke has touched.
	for (Tests::FTestPaintScene* Scene : { &CancelledScene, &FreshScene })
	{
		FTextureGpuBackend Backend;
		if (!TestTrue(TEXT("The fragmented mesh is painted on the GPU"), Backend.BeginTarget(FMeshPaintTargetKey(Scene->Component))))
		{
			return false;
		}
		Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
		Backend.Commit(FMeshPaintCommitCompletion());
	}
	const FImage CancelledThenCommitted = Tests::GetSourceImage(CancelledTexture);
	const FImage Fresh = Tests::GetSourceImage(FreshTexture);
	TestTrue(TEXT("The committed stroke painted something"), Tests::CountDifferentTexels(Fresh, StartImage, 0) > 0);
	TestEqual(TEXT("After a cancel, the same stroke commits the same image as on a fresh texture, bit for bit"), Tests::CountDifferentTexels(CancelledThenCommitted, Fresh, 0), 0);

	Session.ReleaseAll();
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/**
	 * Paints one dab on a fresh pattern texture of the mesh through a backend with a paint session, and returns the committed
	 * source. The session's seam gutter is set first when InSeamGutterTexels is set, and left untouched otherwise.
	 */
	static TOptional<FImage> PaintWithSeamGutter(FAutomationTestBase& InOutTest, UStaticMesh* InMesh, const FIntPoint InSize, FMeshPaintDab const& InDab, FMeshPaintBrush const& InBrush,
		const TOptional<int32> InSeamGutterTexels)
	{
		UTexture2D* Texture = MakeTestTexture(InSize, &GetPatternTexel);
		FTestPaintScene Scene(InMesh, Texture);
		if (!Scene.IsValid())
		{
			return {};
		}

		UE::MeshPaintingCore::FMeshPaintSession PaintSession;
		UMeshComponent* Components[] = { Scene.Component };
		PaintSession.SetComponents(Components);
		if (InSeamGutterTexels.IsSet())
		{
			PaintSession.SetSeamGutterTexels(InSeamGutterTexels.GetValue());
		}
		{
			FTextureGpuBackend Backend(&PaintSession);
			if (!InOutTest.TestTrue(TEXT("The fragmented mesh is painted on the GPU"), Backend.BeginTarget(FMeshPaintTargetKey(Scene.Component))))
			{
				return {};
			}
			Backend.ApplyDabs(MakeArrayView(&InDab, 1), InBrush);
			Backend.Commit(FMeshPaintCommitCompletion());
		}
		return GetSourceImage(Texture);
	}

	/** Distance in texels from the center of a texel to the texel rect of an island, 0 inside it. */
	static double GetDistanceToIsland(const int32 InX, const int32 InY, FIntRect const& InIsland)
	{
		const double DistanceX = FMath::Max3((double)InIsland.Min.X - (InX + 0.5), 0.0, (InX + 0.5) - (double)InIsland.Max.X);
		const double DistanceY = FMath::Max3((double)InIsland.Min.Y - (InY + 0.5), 0.0, (InY + 0.5) - (double)InIsland.Max.Y);
		return FMath::Sqrt(DistanceX * DistanceX + DistanceY * DistanceY);
	}

	/** Where the texels a stroke changed are, by their distance to the painted quad's island and to the nearest island. */
	struct FChangedTexelCounts
	{
		int32 NumInside = 0;
		/** Within one texel of the painted island. */
		int32 NumFirstRing = 0;
		/** More than one and up to two texels from the painted island. */
		int32 NumSecondRing = 0;
		/** Outside the painted island and its two rings. */
		int32 NumElsewhere = 0;
		/** More than two texels from every island. */
		int32 NumFarFromEveryIsland = 0;
	};

	static FChangedTexelCounts CountChangedTexels(FImage const& InImage, const FIntPoint InSize, FIntRect const& InIsland, TConstArrayView<FIntRect> InAllIslands)
	{
		FChangedTexelCounts Counts;
		const TArrayView64<const FColor> Texels = InImage.AsBGRA8();
		for (int32 Y = 0; Y < InSize.Y; ++Y)
		{
			for (int32 X = 0; X < InSize.X; ++X)
			{
				if (Texels[(int64)Y * InSize.X + X] == GetPatternTexel(X, Y))
				{
					continue;
				}
				const double Distance = GetDistanceToIsland(X, Y, InIsland);
				if (Distance <= 0.0)
				{
					++Counts.NumInside;
				}
				else if (Distance <= 1.0)
				{
					++Counts.NumFirstRing;
				}
				else if (Distance <= 2.0)
				{
					++Counts.NumSecondRing;
				}
				else
				{
					++Counts.NumElsewhere;
				}

				double NearestDistance = MAX_dbl;
				for (FIntRect const& Island : InAllIslands)
				{
					NearestDistance = FMath::Min(NearestDistance, GetDistanceToIsland(X, Y, Island));
				}
				if (NearestDistance > 2.0)
				{
					++Counts.NumFarFromEveryIsland;
				}
			}
		}
		return Counts;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendSeamGutterTest, "Editor.MeshPainting.Gpu.TextureBackend.SeamGutterFromSession", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendSeamGutterTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();

	// Islands 6 texels apart, so the 2 texel gutters of two islands never meet.
	const FIntPoint Size(256, 256);
	constexpr int32 IslandTexels = 4;
	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(Size, (float)IslandTexels, 6.0f, Storage);
	UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
	if (!TestNotNull(TEXT("The fragmented mesh was built"), Mesh))
	{
		return false;
	}

	constexpr int32 NumQuads = Tests::GFragmentedQuadsPerSide * Tests::GFragmentedQuadsPerSide;
	TArray<FIntRect> Islands;
	for (int32 QuadIndex = 0; QuadIndex < NumQuads; ++QuadIndex)
	{
		const FVector2f FirstCorner = Storage.UVs[QuadIndex * 4] * FVector2f(Size);
		const FIntPoint IslandMin(FMath::RoundToInt32(FirstCorner.X), FMath::RoundToInt32(FirstCorner.Y));
		Islands.Add(FIntRect(IslandMin, IslandMin + FIntPoint(IslandTexels, IslandTexels)));
	}

	// A quad in the middle of the grid, with a neighbour on each side. A texel is 2.5 units. The dab reaches every inside texel
	// of the quad, whose centers are at most 5.3 units away, and no inside texel of a neighbour, at 6.25 units and more. It
	// reaches the middle of each edge of the quad, which is where the gutter texels next to it take their positions.
	constexpr int32 Quad = 4 * Tests::GFragmentedQuadsPerSide + 3;
	const FIntRect Island = Islands[Quad];
	FMeshPaintDab Dab;
	Dab.Location = FVector((Quad % Tests::GFragmentedQuadsPerSide + 0.5) * Tests::GFragmentedQuadSize, (Quad / Tests::GFragmentedQuadsPerSide + 0.5) * Tests::GFragmentedQuadSize, 0.0);
	Dab.Normal = FVector::UpVector;
	const FMeshPaintBrush Brush = Tests::MakeHardBrush(0.575f * Tests::GFragmentedQuadSize);

	const TOptional<FImage> Width0 = Tests::PaintWithSeamGutter(*this, Mesh, Size, Dab, Brush, 0);
	const TOptional<FImage> Width1 = Tests::PaintWithSeamGutter(*this, Mesh, Size, Dab, Brush, 1);
	const TOptional<FImage> Width2 = Tests::PaintWithSeamGutter(*this, Mesh, Size, Dab, Brush, 2);
	const TOptional<FImage> Untouched = Tests::PaintWithSeamGutter(*this, Mesh, Size, Dab, Brush, {});
	if (!Width0.IsSet() || !Width1.IsSet() || !Width2.IsSet() || !Untouched.IsSet())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		Session.ReleaseAll();
		return true;
	}

	const Tests::FChangedTexelCounts Counts0 = Tests::CountChangedTexels(*Width0, Size, Island, Islands);
	TestEqual(TEXT("Width 0: every inside texel of the quad changes"), Counts0.NumInside, IslandTexels * IslandTexels);
	TestEqual(TEXT("Width 0: no texel outside the quad's island changes"), Counts0.NumFirstRing + Counts0.NumSecondRing + Counts0.NumElsewhere, 0);

	const Tests::FChangedTexelCounts Counts1 = Tests::CountChangedTexels(*Width1, Size, Island, Islands);
	TestEqual(TEXT("Width 1: every inside texel of the quad changes"), Counts1.NumInside, IslandTexels * IslandTexels);
	TestTrue(TEXT("Width 1: texels one texel from the quad's island change"), Counts1.NumFirstRing > 0);
	TestEqual(TEXT("Width 1: no texel two texels from the quad's island changes"), Counts1.NumSecondRing, 0);
	TestEqual(TEXT("Width 1 paints what a session whose setting was never touched paints, bit for bit"), Tests::CountDifferentTexels(*Width1, *Untouched, 0), 0);

	const Tests::FChangedTexelCounts Counts2 = Tests::CountChangedTexels(*Width2, Size, Island, Islands);
	TestEqual(TEXT("Width 2: every inside texel of the quad changes"), Counts2.NumInside, IslandTexels * IslandTexels);
	TestEqual(TEXT("Width 2: as many texels one texel from the quad's island change as at width 1"), Counts2.NumFirstRing, Counts1.NumFirstRing);
	TestTrue(TEXT("Width 2: texels two texels from the quad's island change"), Counts2.NumSecondRing > 0);
	TestEqual(TEXT("Width 2: no changed texel is more than two texels from every island"), Counts2.NumFarFromEveryIsland, 0);

	Session.ReleaseAll();
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/** A fill moves the channels it writes from the start value toward the paint color by the strength, here without alpha. */
	static FColor GetExpectedFillTexel(FColor const& InStart, FMeshPaintBrush const& InBrush)
	{
		const FLinearColor Start = InStart.ReinterpretAsLinear();
		FLinearColor Filled = FMath::Lerp(Start, InBrush.PaintColor, FMath::Clamp(InBrush.Strength, 0.0f, 1.0f));
		Filled.A = Start.A;
		return Filled.QuantizeRound();
	}

	/**
	 * Where the texels of a fill of the box are. The UVs of the mesh may be stored at half precision, so a texel whose distance
	 * to an island is close to the gutter width may fall on either side and is only counted as one of the two.
	 */
	struct FFillTexelCounts
	{
		/** Inside an island or well within the gutter. */
		int32 NumCovered = 0;
		int32 NumCoveredNotFilled = 0;
		/** Well outside every gutter. */
		int32 NumUncovered = 0;
		int32 NumUncoveredChanged = 0;
		/** Near the gutter edge, and neither the start value nor the fill. */
		int32 NumNearGutterEdgeWrong = 0;
	};

	static FFillTexelCounts CountFillTexels(FImage const& InImage, const FIntPoint InSize, FTestGeometryStorage const& InBoxStorage, FMeshPaintBrush const& InBrush)
	{
		TArray<FBox2D> Islands;
		for (int32 FirstVertex = 0; FirstVertex + 3 < InBoxStorage.UVs.Num(); FirstVertex += 4)
		{
			// Corner 0 of a box face is the low corner of its island, corner 3 the high one.
			Islands.Emplace(FVector2D(InBoxStorage.UVs[FirstVertex] * FVector2f(InSize)), FVector2D(InBoxStorage.UVs[FirstVertex + 3] * FVector2f(InSize)));
		}

		constexpr double GutterTexels = (double)UE::MeshPaintingCore::GDefaultSeamGutterTexels;
		constexpr double EdgeBand = 0.1;
		FFillTexelCounts Counts;
		const TArrayView64<const FColor> Texels = InImage.AsBGRA8();
		for (int32 Y = 0; Y < InSize.Y; ++Y)
		{
			for (int32 X = 0; X < InSize.X; ++X)
			{
				const FVector2D Center(X + 0.5, Y + 0.5);
				double Distance = MAX_dbl;
				for (FBox2D const& Island : Islands)
				{
					Distance = FMath::Min(Distance, FMath::Sqrt(Island.ComputeSquaredDistanceToPoint(Center)));
				}

				FColor const& Texel = Texels[(int64)Y * InSize.X + X];
				const FColor Start = GetPatternTexel(X, Y);
				const bool bFilled = IsNearColor(Texel, GetExpectedFillTexel(Start, InBrush), 1);
				if (Distance <= GutterTexels - EdgeBand)
				{
					++Counts.NumCovered;
					Counts.NumCoveredNotFilled += bFilled ? 0 : 1;
				}
				else if (Distance > GutterTexels + EdgeBand)
				{
					++Counts.NumUncovered;
					Counts.NumUncoveredChanged += (Texel == Start) ? 0 : 1;
				}
				else if (!bFilled && Texel != Start)
				{
					++Counts.NumNearGutterEdgeWrong;
				}
			}
		}
		return Counts;
	}

	/** Fills the components in one stroke and ends it. Returns the number of components the stroke painted before it ended. */
	static int32 RunFill(FAutomationTestBase& InOutTest, TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, TCHAR const* InCase)
	{
		FMeshPaintStroke Stroke(InComponents, EMeshPaintStrokeTarget::MeshPaintTexture, InBrush, INVTEXT("Mesh paint test fill"));
		InOutTest.TestTrue(FString::Printf(TEXT("%s: the texture backend has a fill"), InCase), Stroke.Fill());
		const int32 NumPainted = Stroke.GetPaintedComponents().Num();
		Stroke.End();
		return NumPainted;
	}

	/** Fills a plane whose UVs cover the whole texture, and checks every texel of the committed source. */
	static void TestFillWholePlane(FAutomationTestBase& InOutTest, const FIntPoint InSize, FMeshPaintBrush const& InBrush, TCHAR const* InCase)
	{
		const FColor StartColor(64, 96, 128, 200);
		UTexture2D* Texture = MakeTestTexture(InSize, [&StartColor](const int32 InX, const int32 InY) -> FColor
		{
			return StartColor;
		});
		FTestPaintScene Scene(nullptr, Texture);
		if (!Scene.IsValid())
		{
			InOutTest.AddInfo(FString::Printf(TEXT("%s: skipped, the test scene could not be set up."), InCase));
			return;
		}

		UMeshComponent* Components[] = { Scene.Component };
		RunFill(InOutTest, Components, InBrush, InCase);

		const FImage Image = GetSourceImage(Texture);
		if (!InOutTest.TestTrue(FString::Printf(TEXT("%s: the committed source keeps its size"), InCase), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == InSize.X && Image.SizeY == InSize.Y))
		{
			return;
		}
		const FColor Expected = GetExpectedFillTexel(StartColor, InBrush);
		int32 NumNotFilled = 0;
		for (FColor const& Texel : Image.AsBGRA8())
		{
			NumNotFilled += IsNearColor(Texel, Expected, 1) ? 0 : 1;
		}
		InOutTest.TestEqual(FString::Printf(TEXT("%s: every texel is filled"), InCase), NumNotFilled, 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendFillTest, "Editor.MeshPainting.Gpu.TextureBackend.Fill", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendFillTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}
	if (GEditor == nullptr || GEditor->Trans == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no transaction buffer."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();
	ON_SCOPE_EXIT
	{
		UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	};

	const FIntPoint Size(256, 256);
	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeBoxGeometry(Storage);
	UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
	if (!TestNotNull(TEXT("The box mesh was built"), Mesh))
	{
		return false;
	}

	// The fill ignores the flow, the culling and the radius of the brush.
	FMeshPaintBrush Brush;
	Brush.Radius = 1.0f;
	Brush.Strength = 0.5f;
	Brush.Flow = 0.0f;
	Brush.PaintColor = FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);
	Brush.bOnlyFrontFacing = true;
	Brush.BackfaceAngle = 1.0f;

	const bool UseGpuValues[] = { false, true };
	TOptional<FImage> FilledImages[2];
	for (const bool bUseGpu : UseGpuValues)
	{
		TCHAR const* BackendName = bUseGpu ? TEXT("GPU") : TEXT("CPU");
		BackendChoice.UseGpu(bUseGpu);

		// Every covered texel of the box is filled, and nothing else changes.
		{
			UTexture2D* Texture = Tests::MakeTestTexture(Size, &Tests::GetPatternTexel);
			Tests::FTestPaintScene Scene(Mesh, Texture);
			if (!Scene.IsValid())
			{
				AddInfo(TEXT("Skipped, the test scene could not be set up."));
				return true;
			}
			const FImage StartImage = Tests::GetSourceImage(Texture);

			// Entries that were undone are still in the queue until the next transaction drops them.
			const int32 NumActiveTransactions = GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("%s: the fill paints the component"), BackendName), Tests::RunFill(*this, Components, Brush, BackendName), 1);
			const bool bFillRecordedTransaction = TestEqual(FString::Printf(TEXT("%s: the fill records one undo entry"), BackendName),
				GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount(), NumActiveTransactions + 1);
			if (bUseGpu)
			{
				TestNotNull(TEXT("The GPU fill ran on the GPU backend"), Session.FindWorkingTexture(Texture));
			}

			const FImage Image = Tests::GetSourceImage(Texture);
			const Tests::FFillTexelCounts Counts = Tests::CountFillTexels(Image, Size, Storage, Brush);
			TestTrue(FString::Printf(TEXT("%s: the box covers texels (%d)"), BackendName, Counts.NumCovered), Counts.NumCovered > Size.X * Size.Y / 2);
			TestEqual(FString::Printf(TEXT("%s: every covered texel is filled, its alpha kept"), BackendName), Counts.NumCoveredNotFilled, 0);
			TestTrue(FString::Printf(TEXT("%s: the box leaves texels uncovered (%d)"), BackendName, Counts.NumUncovered), Counts.NumUncovered > 0);
			TestEqual(FString::Printf(TEXT("%s: every uncovered texel is bit exact"), BackendName), Counts.NumUncoveredChanged, 0);
			TestEqual(FString::Printf(TEXT("%s: a texel at the gutter edge is either filled or bit exact"), BackendName), Counts.NumNearGutterEdgeWrong, 0);
			FilledImages[bUseGpu ? 1 : 0] = Image;

			// Without the fill's entry an undo would revert something else.
			if (bFillRecordedTransaction)
			{
				GEditor->UndoTransaction();
				TestEqual(FString::Printf(TEXT("%s: undo restores the texture bit for bit"), BackendName), Tests::CountDifferentTexels(Tests::GetSourceImage(Texture), StartImage, 0), 0);
			}
		}

		// At strength 0 the fill changes nothing and leaves no undo entry.
		{
			UTexture2D* Texture = Tests::MakeTestTexture(Size, &Tests::GetPatternTexel);
			Tests::FTestPaintScene Scene(Mesh, Texture);
			const FImage StartImage = Tests::GetSourceImage(Texture);
			FMeshPaintBrush NoStrengthBrush = Brush;
			NoStrengthBrush.Strength = 0.0f;

			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("%s: a fill at strength 0 paints no component"), BackendName), Tests::RunFill(*this, Components, NoStrengthBrush, BackendName), 0);
			TestEqual(FString::Printf(TEXT("%s: a fill at strength 0 leaves the texture bit exact"), BackendName), Tests::CountDifferentTexels(Tests::GetSourceImage(Texture), StartImage, 0), 0);
			TestEqual(FString::Printf(TEXT("%s: a fill at strength 0 leaves no undo entry"), BackendName), GEditor->Trans->GetQueueLength(), QueueLength);
		}

		// Two components that share one texture asset fill it once.
		{
			UTexture2D* SharedTexture = Tests::MakeTestTexture(Size, &Tests::GetPatternTexel);
			Tests::FTestPaintScene SceneA(Mesh, Tests::MakeTestTexture(Size, &Tests::GetPatternTexel));
			Tests::FTestPaintScene SceneB(Mesh, Tests::MakeTestTexture(Size, &Tests::GetPatternTexel));
			if (!SceneA.IsValid() || !SceneB.IsValid())
			{
				AddInfo(TEXT("Skipped, the test scene could not be set up."));
				return true;
			}
			SceneA.Component->MeshPaintTextureAsset = SharedTexture;
			SceneB.Component->MeshPaintTextureAsset = SharedTexture;
			TestTrue(TEXT("Both components use the shared texture"), SceneA.Component->GetMeshPaintTexture() == SharedTexture && SceneB.Component->GetMeshPaintTexture() == SharedTexture);

			UMeshComponent* Components[] = { SceneA.Component, SceneB.Component };
			TestEqual(FString::Printf(TEXT("%s: the fill paints both components"), BackendName), Tests::RunFill(*this, Components, Brush, BackendName), 2);
			const FImage SharedImage = Tests::GetSourceImage(SharedTexture);
			if (FilledImages[bUseGpu ? 1 : 0].IsSet())
			{
				TestEqual(FString::Printf(TEXT("%s: two components sharing a texture fill it once, bit for bit"), BackendName), Tests::CountDifferentTexels(SharedImage, FilledImages[bUseGpu ? 1 : 0].GetValue(), 0), 0);
			}
		}

		// A texture size that is not a multiple of the tile size.
		Tests::TestFillWholePlane(*this, FIntPoint(100, 60), Brush, bUseGpu ? TEXT("GPU, 100 x 60") : TEXT("CPU, 100 x 60"));
	}

	if (FilledImages[0].IsSet() && FilledImages[1].IsSet())
	{
		TestEqual(TEXT("Every texel of the GPU fill matches the CPU fill"), Tests::CountDifferentTexels(FilledImages[0].GetValue(), FilledImages[1].GetValue(), Tests::ParityTolerance), 0);
	}

	// More tiles than one pass takes. The CPU backend is left out, its per texel bookkeeping makes this size slow.
	const FIntPoint LargeSize(2048, 2048);
	TestTrue(TEXT("The large texture has more tiles than one pass takes"), FMath::DivideAndRoundUp(LargeSize.X, GAtlasTileSize) * FMath::DivideAndRoundUp(LargeSize.Y, GAtlasTileSize) > 32768);
	BackendChoice.UseGpu(true);
	Tests::TestFillWholePlane(*this, LargeSize, Brush, TEXT("GPU, 2048 x 2048"));
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/** Linear values of a test paint texture, read back from a stroke and from the texture source after the stroke ended. */
	struct FAlphaStrokeResult
	{
		TArray<FLinearColor> Samples;
		FImage Image;
	};

	/**
	 * An alpha whose top left quadrant (U and V below 0.5) is white and the rest black, so a mirror on either axis shows.
	 * Its render resource is built before it returns, uncompressed, linear and with every mip resident. The quadrant edges fall
	 * on even texels down to 2 x 2, so the 2 x 2 average of each GPU mip is exactly the box filter of the CPU decode.
	 * @param bInVirtualTextured	Asks for a virtual textured alpha. The project may not allow one.
	 */
	static UTexture2D* MakeQuadrantAlpha(const bool bInVirtualTextured = false)
	{
		const int32 Size = bInVirtualTextured ? 256 : 64;
		TArray<FColor> Texels;
		Texels.SetNumUninitialized(Size * Size);
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				Texels[Y * Size + X] = (X < Size / 2 && Y < Size / 2) ? FColor(255, 255, 255, 255) : FColor(0, 0, 0, 255);
			}
		}

		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->SRGB = false;
		Texture->CompressionSettings = TC_VectorDisplacementmap;
		Texture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_SimpleAverage;
		Texture->NeverStream = true;
		Texture->VirtualTextureStreaming = bInVirtualTextured;
		// FColor is laid out as BGRA.
		Texture->GetPartial<FTextureBuildData>().Source.Init(Size, Size, 1, 1, TSF_BGRA8, (uint8 const*)Texels.GetData());
		Texture->UpdateResource();
		FTextureCompilingManager::Get().FinishCompilation({ Texture });
		FlushRenderingCommands();
		return Texture;
	}

	/** A paint texture for the engine plane. At 100 x 100, one texel per world unit. */
	static UTexture2D* MakeAlphaTestPaintTexture(const FIntPoint InSize = FIntPoint(100, 100))
	{
		return MakeTestTexture(InSize, [](const int32, const int32) -> FColor
		{
			return FColor(64, 64, 64, 64);
		});
	}

	/**
	 * Paints one dab on a new plane and samples it before the stroke ends.
	 * @param InBeforeApply	Runs on the stroke after it was created and before the dab is applied.
	 */
	static FAlphaStrokeResult RunAlphaStroke(FMeshPaintBrush const& InBrush, FMeshPaintDab const& InDab, TConstArrayView<FVector> InLocations, UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr,
		TFunctionRef<void(FMeshPaintStroke&)> InBeforeApply = [](FMeshPaintStroke&) {})
	{
		FAlphaStrokeResult Result;
		UTexture2D* Texture = MakeAlphaTestPaintTexture();
		FTestPaintScene Scene(nullptr, Texture);
		if (!Scene.IsValid())
		{
			return Result;
		}

		UMeshComponent* Components[] = { Scene.Component };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, InBrush, INVTEXT("Mesh paint test stroke"), InSession);
		InBeforeApply(Stroke);
		Stroke.ApplyDab(InDab);
		for (FMeshPaintSample const& Sample : Stroke.Sample(InLocations, 1.0f))
		{
			Result.Samples.Add(Sample.Color);
		}
		Stroke.End();
		Result.Image = GetSourceImage(Texture);
		return Result;
	}

	/** Paints one dab, in one stroke, on two planes at the same place, one with a 100 x 100 texture and one with a 400 x 400 texture. */
	static bool RunTwoTextureAlphaStroke(FMeshPaintBrush const& InBrush, FMeshPaintDab const& InDab, FImage& OutSmallImage, FImage& OutLargeImage)
	{
		UTexture2D* SmallTexture = MakeAlphaTestPaintTexture(FIntPoint(100, 100));
		UTexture2D* LargeTexture = MakeAlphaTestPaintTexture(FIntPoint(400, 400));
		FTestPaintScene SmallScene(nullptr, SmallTexture);
		FTestPaintScene LargeScene(nullptr, LargeTexture);
		if (!SmallScene.IsValid() || !LargeScene.IsValid())
		{
			return false;
		}

		UMeshComponent* Components[] = { SmallScene.Component, LargeScene.Component };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, InBrush, INVTEXT("Mesh paint test stroke"));
		Stroke.ApplyDab(InDab);
		Stroke.End();
		OutSmallImage = GetSourceImage(SmallTexture);
		OutLargeImage = GetSourceImage(LargeTexture);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendAlphaTest, "Editor.MeshPainting.Gpu.TextureBackend.Alpha", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendAlphaTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	const bool bCanRunGpu = CanRunGpuBackend();
	if (!bCanRunGpu)
	{
		AddInfo(TEXT("The GPU part was skipped, there is no GPU that can run the paint shaders."));
	}

	Tests::FScopedBackendChoice BackendChoice;
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	ON_SCOPE_EXIT
	{
		UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	};

	// The garbage collection below must not take it.
	const TStrongObjectPtr<UTexture2D> Alpha(Tests::MakeQuadrantAlpha());

	FMeshPaintBrush Brush;
	Brush.Radius = 20.0f;
	Brush.Strength = 0.8f;
	// Hardness has no effect with an alpha.
	Brush.Falloff = 0.7f;
	Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	Brush.Alpha = Alpha.Get();

	// With normal +Z and tangent +Y, AxisY is +Y and AxisX = Normal x AxisY is -X. The top of the alpha is on the +Y side of
	// the dab and its left side (U below 0.5) on the +X side, so the white quadrant paints the (+X, +Y) quadrant of the dab.
	FMeshPaintDab Dab;
	Dab.Location = FVector(25.0, 25.0, 0.0);
	Dab.Normal = FVector::UpVector;
	Dab.Tangent = FVector(0.0, 1.0, 0.0);

	const float StartBlue = 64.0f / 255.0f;
	const float PaintedBlue = StartBlue + (1.0f - StartBlue) * Brush.Strength;
	const double R = (double)Brush.Radius;
	// In the (+X, +Y) quadrant of the dab, in the (-X, -Y) quadrant (where angle 180 turns the white quadrant), in the two
	// mirrored quadrants, at in plane offset (0.9 R, 0.9 R), which is outside the round brush, and past the top of the square.
	const FVector Locations[] = {
		Dab.Location + FVector(0.5 * R, 0.5 * R, 0.0), Dab.Location + FVector(0.3 * R, 0.6 * R, 0.0), Dab.Location + FVector(0.6 * R, 0.4 * R, 0.0),
		Dab.Location + FVector(-0.5 * R, -0.5 * R, 0.0), Dab.Location + FVector(-0.3 * R, -0.6 * R, 0.0), Dab.Location + FVector(-0.6 * R, -0.4 * R, 0.0),
		Dab.Location + FVector(-0.5 * R, 0.5 * R, 0.0), Dab.Location + FVector(0.5 * R, -0.5 * R, 0.0),
		Dab.Location + FVector(0.9 * R, 0.9 * R, 0.0),
		Dab.Location + FVector(0.5 * R, 1.15 * R, 0.0),
	};
	constexpr int32 PositiveStart = 0;
	constexpr int32 NegativeStart = 3;
	constexpr int32 MirroredStart = 6;
	constexpr int32 CornerIndex = 8;
	constexpr int32 OutsideIndex = 9;

	const auto TestBlue = [this](FString const& InWhat, Tests::FAlphaStrokeResult const& InResult, const int32 InIndex, const float InExpected, const float InTolerance)
	{
		if (!InResult.Samples.IsValidIndex(InIndex))
		{
			AddError(FString::Printf(TEXT("%s: no sample"), *InWhat));
			return;
		}
		const float Blue = InResult.Samples[InIndex].B;
		TestTrue(FString::Printf(TEXT("%s (blue %f, expected %f)"), *InWhat, Blue, InExpected), FMath::IsNearlyEqual(Blue, InExpected, InTolerance));
	};
	const auto TestRange = [&TestBlue, &Locations](TCHAR const* InCase, TCHAR const* InWhat, Tests::FAlphaStrokeResult const& InResult, const int32 InStart, const int32 InEnd, const float InExpected, const float InTolerance)
	{
		for (int32 Index = InStart; Index < InEnd; ++Index)
		{
			TestBlue(FString::Printf(TEXT("%s: %s %s"), InCase, *Locations[Index].ToString(), InWhat), InResult, Index, InExpected, InTolerance);
		}
	};

	// The plane is two triangles that meet along X + Y = 0. This dab puts the top and right edges of the square, where the
	// white quadrant ends sharply, across that diagonal.
	FMeshPaintDab DiagonalDab = Dab;
	DiagonalDab.Location = FVector(-15.0, -15.0, 0.0);

	TOptional<FImage> TangentImages[2];
	TOptional<FImage> DiagonalImages[2];
	TOptional<FImage> SmallImages[2];
	TOptional<FImage> LargeImages[2];
	const bool UseGpuValues[] = { false, true };
	for (const bool bUseGpu : UseGpuValues)
	{
		if (bUseGpu && !bCanRunGpu)
		{
			continue;
		}
		TCHAR const* BackendName = bUseGpu ? TEXT("GPU") : TEXT("CPU");
		const int32 BackendIndex = bUseGpu ? 1 : 0;
		BackendChoice.UseGpu(bUseGpu);

		// Tangent +Y: the white quadrant paints the (+X, +Y) quadrant of the dab.
		const Tests::FAlphaStrokeResult Tangent = Tests::RunAlphaStroke(Brush, Dab, Locations);
		if (Tangent.Samples.Num() != UE_ARRAY_COUNT(Locations))
		{
			AddInfo(TEXT("Skipped, the test scene could not be set up."));
			return true;
		}
		const FString TangentCase = FString::Printf(TEXT("%s, tangent +Y"), BackendName);
		TestRange(*TangentCase, TEXT("is painted at Strength"), Tangent, PositiveStart, NegativeStart, PaintedBlue, 0.01f);
		TestRange(*TangentCase, TEXT("is unchanged"), Tangent, NegativeStart, MirroredStart, StartBlue, 0.002f);
		TestRange(*TangentCase, TEXT("is unchanged, the alpha is not mirrored"), Tangent, MirroredStart, CornerIndex, StartBlue, 0.002f);
		TestBlue(FString::Printf(TEXT("%s: the texel at (0.9 R, 0.9 R) is painted"), *TangentCase), Tangent, CornerIndex, PaintedBlue, 0.01f);
		TestBlue(FString::Printf(TEXT("%s: past the square nothing is painted"), *TangentCase), Tangent, OutsideIndex, StartBlue, 0.002f);
		TangentImages[BackendIndex] = Tangent.Image;

		// Angle 180 turns the white quadrant onto the (-X, -Y) quadrant.
		FMeshPaintBrush TurnedBrush = Brush;
		TurnedBrush.AlphaAngle = 180.0f;
		const Tests::FAlphaStrokeResult Turned = Tests::RunAlphaStroke(TurnedBrush, Dab, Locations);
		const FString TurnedCase = FString::Printf(TEXT("%s, angle 180"), BackendName);
		TestRange(*TurnedCase, TEXT("is unchanged"), Turned, PositiveStart, NegativeStart, StartBlue, 0.002f);
		TestRange(*TurnedCase, TEXT("is painted at Strength"), Turned, NegativeStart, MirroredStart, PaintedBlue, 0.01f);
		TestRange(*TurnedCase, TEXT("is unchanged, the alpha is not mirrored"), Turned, MirroredStart, CornerIndex, StartBlue, 0.002f);

		// The sharp edges of the alpha across the edge between two triangles.
		DiagonalImages[BackendIndex] = Tests::RunAlphaStroke(Brush, DiagonalDab, {}).Image;

		// Two textures of very different texel sizes in one stroke. Each one takes the mip of its own texels.
		FImage SmallImage;
		FImage LargeImage;
		if (Tests::RunTwoTextureAlphaStroke(Brush, Dab, SmallImage, LargeImage))
		{
			SmallImages[BackendIndex] = MoveTemp(SmallImage);
			LargeImages[BackendIndex] = MoveTemp(LargeImage);
		}

		// An alpha without a source, which has no render resource either, paints the round brush.
		const Tests::FAlphaStrokeResult Round = [&Brush, &Dab, &Locations]()
		{
			FMeshPaintBrush RoundBrush = Brush;
			RoundBrush.Alpha = nullptr;
			return Tests::RunAlphaStroke(RoundBrush, Dab, Locations);
		}();
		{
			FMeshPaintBrush NoSourceBrush = Brush;
			NoSourceBrush.Alpha = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
			const Tests::FAlphaStrokeResult NoSource = Tests::RunAlphaStroke(NoSourceBrush, Dab, Locations);
			TestTrue(FString::Printf(TEXT("%s: the round brush painted something"), BackendName), Round.Samples.IsValidIndex(0) && Round.Samples[0].B > StartBlue + 0.01f);
			TestEqual(FString::Printf(TEXT("%s: an alpha without a source paints exactly as the round brush"), BackendName), Tests::CountDifferentTexels(Round.Image, NoSource.Image, 0), 0);
		}

		// The GPU samples the texture itself and has no plain texture to sample in a virtual textured one.
		if (bUseGpu)
		{
			const TStrongObjectPtr<UTexture2D> VirtualAlpha(Tests::MakeQuadrantAlpha(true));
			if (VirtualAlpha->IsCurrentlyVirtualTextured())
			{
				FMeshPaintBrush VirtualBrush = Brush;
				VirtualBrush.Alpha = VirtualAlpha.Get();
				const Tests::FAlphaStrokeResult Virtual = Tests::RunAlphaStroke(VirtualBrush, Dab, Locations);
				TestEqual(TEXT("GPU: a virtual textured alpha paints exactly as the round brush"), Tests::CountDifferentTexels(Round.Image, Virtual.Image, 0), 0);
			}
			else
			{
				AddInfo(TEXT("The virtual textured alpha case was skipped, the project does not make the texture virtual textured."));
			}

			// A stroke that only paints through the GPU never decodes the alpha.
			UE::MeshPaintingCore::FMeshPaintSession Session;
			const Tests::FAlphaStrokeResult GpuOnly = Tests::RunAlphaStroke(Brush, Dab, Locations, &Session);
			TestBlue(TEXT("GPU, session: the (+X, +Y) quadrant is painted"), GpuOnly, PositiveStart, PaintedBlue, 0.01f);
			TestEqual(TEXT("GPU, session: a stroke on a plain static mesh decodes no alpha"), Session.GetNumBrushAlphas(), 0);

			// A spline mesh goes to the inner CPU backend, which decodes the alpha when the brush is set, so the texture can be
			// collected before the first dab and the spline still takes the alpha.
			Tests::FTestPaintScene SplineScene(FTransform::Identity, USplineMeshComponent::StaticClass());
			Tests::FTestPaintScene RoundSplineScene(FTransform::Identity, USplineMeshComponent::StaticClass());
			Tests::FTestPaintScene PlainScene;
			if (SplineScene.IsValid() && RoundSplineScene.IsValid() && PlainScene.IsValid())
			{
				FMeshPaintBrush LargeBrush = Brush;
				LargeBrush.Radius = 200.0f;
				LargeBrush.bOnlyFrontFacing = false;
				FMeshPaintDab CenterDab = Dab;
				CenterDab.Location = FVector::ZeroVector;
				const FImage SplineStart = Tests::GetSourceImage(SplineScene.Texture);

				UE::MeshPaintingCore::FMeshPaintSession SplineSession;
				{
					FMeshPaintBrush CollectedBrush = LargeBrush;
					CollectedBrush.Alpha = Tests::MakeQuadrantAlpha();
					const TWeakObjectPtr<UTexture2D> WeakAlpha = CollectedBrush.Alpha.Get();
					UMeshComponent* Components[] = { SplineScene.Component, PlainScene.Component };
					FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, CollectedBrush, INVTEXT("Mesh paint test stroke"), &SplineSession);
					TestEqual(TEXT("GPU, spline: a stroke with a spline mesh decodes the alpha when the brush is set"), SplineSession.GetNumBrushAlphas(), 1);
					CollectedBrush.Alpha = nullptr;
					WeakAlpha->MarkAsGarbage();
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
					TestFalse(TEXT("GPU, spline: the alpha texture was garbage collected before the first dab"), WeakAlpha.IsValid());
					Stroke.ApplyDab(CenterDab);
					Stroke.End();
				}
				{
					UMeshComponent* Components[] = { RoundSplineScene.Component };
					FMeshPaintBrush RoundBrush = LargeBrush;
					RoundBrush.Alpha = nullptr;
					FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, RoundBrush, INVTEXT("Mesh paint test stroke"));
					Stroke.ApplyDab(CenterDab);
					Stroke.End();
				}
				const FImage SplineImage = Tests::GetSourceImage(SplineScene.Texture);
				TestTrue(TEXT("GPU, spline: the spline mesh is painted"), Tests::CountDifferentTexels(SplineImage, SplineStart, Tests::ParityTolerance) > 0);
				TestTrue(TEXT("GPU, spline: the spline mesh takes the alpha, not the round brush"), Tests::CountDifferentTexels(SplineImage, Tests::GetSourceImage(RoundSplineScene.Texture), Tests::ParityTolerance) > 0);
			}
			else
			{
				AddInfo(TEXT("The spline mesh case was skipped, the test scene could not be set up."));
			}
		}

		// The test lets go of the alpha texture once the brush is set, and a garbage collection takes it before the first dab.
		// The GPU holds the texture's RHI texture and the CPU its decoded alpha, so the stroke still paints it. A stroke with a
		// session always takes the registered backend, so the session case only runs on the GPU.
		const bool UseSessionValues[] = { false, true };
		for (const bool bUseSession : UseSessionValues)
		{
			if (bUseSession && !bUseGpu)
			{
				continue;
			}
			UE::MeshPaintingCore::FMeshPaintSession Session;
			FMeshPaintBrush NoAlphaBrush = Brush;
			NoAlphaBrush.Alpha = nullptr;
			const FString Case = FString::Printf(TEXT("%s, %s"), BackendName, bUseSession ? TEXT("session") : TEXT("no session"));
			const Tests::FAlphaStrokeResult Collected = Tests::RunAlphaStroke(NoAlphaBrush, Dab, Locations, bUseSession ? &Session : nullptr, [this, &Brush, &Case](FMeshPaintStroke& InOutStroke)
			{
				FMeshPaintBrush CollectedBrush = Brush;
				CollectedBrush.Alpha = Tests::MakeQuadrantAlpha();
				const TWeakObjectPtr<UTexture2D> WeakAlpha = CollectedBrush.Alpha.Get();
				InOutStroke.SetBrush(CollectedBrush);
				CollectedBrush.Alpha = nullptr;
				WeakAlpha->MarkAsGarbage();
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				TestFalse(FString::Printf(TEXT("%s: the alpha texture was garbage collected"), *Case), WeakAlpha.IsValid());
			});
			TestBlue(FString::Printf(TEXT("%s: after the alpha was collected the (+X, +Y) quadrant is painted"), *Case), Collected, PositiveStart, PaintedBlue, 0.01f);
			TestBlue(FString::Printf(TEXT("%s: after the alpha was collected the (-X, -Y) quadrant is unchanged"), *Case), Collected, NegativeStart, StartBlue, 0.002f);
		}
	}

	const auto TestParity = [this](TCHAR const* InWhat, TOptional<FImage> const (&InImages)[2])
	{
		if (InImages[0].IsSet() && InImages[1].IsSet())
		{
			TestEqual(InWhat, Tests::CountDifferentTexels(InImages[0].GetValue(), InImages[1].GetValue(), Tests::ParityTolerance), 0);
		}
	};
	TestParity(TEXT("Every texel of the GPU alpha stroke matches the CPU one"), TangentImages);
	TestParity(TEXT("Alpha edges across a triangle edge: every texel of the GPU stroke matches the CPU one"), DiagonalImages);
	TestParity(TEXT("Two textures in one stroke: every texel of the 100 x 100 texture matches between the backends"), SmallImages);
	TestParity(TEXT("Two textures in one stroke: every texel of the 400 x 400 texture matches between the backends"), LargeImages);
	return true;
}

namespace UE::MeshPaintingGpu::Tests
{
	/** Reads the protected end time of a timed residency request, a reflected property. */
	static TOptional<double> GetForceResidentTimestamp(UTexture2D const* InTexture)
	{
		FDoubleProperty const* Property = FindFProperty<FDoubleProperty>(UStreamableRenderAsset::StaticClass(), TEXT("ForceMipLevelsToBeResidentTimestamp"));
		if (Property == nullptr)
		{
			return {};
		}
		return Property->GetPropertyValue_InContainer(InTexture);
	}

	/** A 512 x 512 alpha with its default streaming settings, so it is streamable when the editor allows it. */
	static UTexture2D* MakeStreamableAlpha()
	{
		constexpr int32 Size = 512;
		TArray<FColor> Texels;
		Texels.SetNumUninitialized(Size * Size);
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				const uint8 Value = (uint8)((X ^ Y) & 0xFF);
				Texels[Y * Size + X] = FColor(Value, Value, Value, 255);
			}
		}

		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->SRGB = false;
		Texture->GetPartial<FTextureBuildData>().Source.Init(Size, Size, 1, 1, TSF_BGRA8, (uint8 const*)Texels.GetData());
		Texture->UpdateResource();
		FTextureCompilingManager::Get().FinishCompilation({ Texture });
		FlushRenderingCommands();
		return Texture;
	}

	/** A streamable alpha with every mip streamed in and no residency request left on it. */
	static UTexture2D* MakeFullyStreamedAlpha()
	{
		UTexture2D* Texture = MakeStreamableAlpha();
		Texture->SetForceMipLevelsToBeResident(30.0f);
		Texture->WaitForStreaming();
		if (FDoubleProperty const* Property = FindFProperty<FDoubleProperty>(UStreamableRenderAsset::StaticClass(), TEXT("ForceMipLevelsToBeResidentTimestamp")))
		{
			Property->SetPropertyValue_InContainer(Texture, 0.0);
		}
		return Texture;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendStreamedAlphaResidencyTest, "Editor.MeshPainting.Gpu.TextureBackend.StreamedAlphaResidency", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendStreamedAlphaResidencyTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	ON_SCOPE_EXIT
	{
		UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	};

	FMeshPaintBrush Brush;
	Brush.Radius = 20.0f;
	Brush.Strength = 0.8f;
	Brush.PaintColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	FMeshPaintDab Dab;
	Dab.Location = FVector(25.0, 25.0, 0.0);
	Dab.Normal = FVector::UpVector;
	const FVector Locations[] = { Dab.Location };

	const TStrongObjectPtr<UTexture2D> Alphas[] = { TStrongObjectPtr<UTexture2D>(Tests::MakeQuadrantAlpha()), TStrongObjectPtr<UTexture2D>(Tests::MakeStreamableAlpha()), TStrongObjectPtr<UTexture2D>(Tests::MakeFullyStreamedAlpha()) };
	TCHAR const* const AlphaNames[] = { TEXT("NeverStream alpha"), TEXT("Default alpha"), TEXT("Fully streamed alpha") };
	for (int32 AlphaIndex = 0; AlphaIndex < UE_ARRAY_COUNT(Alphas); ++AlphaIndex)
	{
		UTexture2D* Alpha = Alphas[AlphaIndex].Get();
		TCHAR const* Name = AlphaNames[AlphaIndex];
		if (Alpha->ShouldMipLevelsBeForcedResident())
		{
			AddInfo(FString::Printf(TEXT("%s: skipped, its mips are already forced resident before the stroke."), Name));
			continue;
		}

		FStreamableRenderResourceState const& State = Alpha->GetStreamableResourceState();
		const bool bFullyResident = !State.IsValid() || State.NumResidentLODs >= State.MaxNumLODs;
		const bool bExpectRequest = Alpha->IsStreamable() && !bFullyResident;
		if (AlphaIndex == UE_ARRAY_COUNT(Alphas) - 1)
		{
			TestTrue(FString::Printf(TEXT("%s: the alpha is streamable and fully streamed in before the stroke"), Name), Alpha->IsStreamable() && bFullyResident);
		}
		AddInfo(FString::Printf(TEXT("%s: streamable %d, %d of %d mips resident."), Name, Alpha->IsStreamable() ? 1 : 0, State.IsValid() ? (int32)State.NumResidentLODs : -1, State.IsValid() ? (int32)State.MaxNumLODs : -1));

		FMeshPaintBrush AlphaBrush = Brush;
		AlphaBrush.Alpha = Alpha;
		bool bForcedDuringStroke = false;
		Tests::RunAlphaStroke(AlphaBrush, Dab, Locations, nullptr, [Alpha, &bForcedDuringStroke](FMeshPaintStroke&)
		{
			bForcedDuringStroke = Alpha->ShouldMipLevelsBeForcedResident();
		});

		if (bExpectRequest)
		{
			TestTrue(FString::Printf(TEXT("%s: a streamed alpha that is not fully resident is forced resident during the stroke"), Name), bForcedDuringStroke);
		}
		else
		{
			TestFalse(FString::Printf(TEXT("%s: an alpha that is not streamable or already fully resident is not forced resident"), Name), bForcedDuringStroke);
		}

		// The request is only ever the timed one, so it lapses by itself and needs no release when the stroke ends.
		TestFalse(FString::Printf(TEXT("%s: the stroke never sets the permanent flag"), Name), (bool)Alpha->bForceMiplevelsToBeResident);
		const TOptional<double> Timestamp = Tests::GetForceResidentTimestamp(Alpha);
		if (TestTrue(FString::Printf(TEXT("%s: the residency timestamp is readable"), Name), Timestamp.IsSet()))
		{
			TestTrue(FString::Printf(TEXT("%s: the request ends at most %.1f seconds from now"), Name, FTextureGpuBackend::BrushAlphaResidentSeconds),
				Timestamp.GetValue() <= FApp::GetCurrentTime() + FTextureGpuBackend::BrushAlphaResidentSeconds + UE_KINDA_SMALL_NUMBER);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureGpuBackendTileCullTest, "Editor.MeshPainting.Gpu.TextureBackend.TileCull", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureGpuBackendTileCullTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	IConsoleVariable* CullTiles = IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.CullTiles"));
	if (!TestNotNull(TEXT("MeshPaint.Gpu.CullTiles exists"), CullTiles))
	{
		return false;
	}
	const bool bCullTilesBefore = CullTiles->GetBool();
	ON_SCOPE_EXIT
	{
		CullTiles->Set(bCullTilesBefore);
	};
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	// The pass that culls tiles must never drop a tile a dab paints: a stroke gives the same texture with it and without it,
	// where the dabs run on every tile of the pages near them. The scene is made to stress the test of a tile against a dab:
	// several pages, the last ones partial, tiles that hold islands from far apart on the surface, a component far from the
	// origin, rotated, and scaled up along one axis and down along another.
	const FIntPoint Size(400, 300);
	const FTransform Transform(FRotator(25.0, 110.0, -40.0), FVector(1.0e6, -2.0e6, 5.0e5), FVector(10.0, 3.0, 0.5));
	struct FCase
	{
		TCHAR const* Name;
		ETextureSourceFormat Format;
		FLinearColor Fill;
		float Radius;
	};
	// A float source above 1 painted white tells a painted texel from the source clamped to 1.
	const FCase Cases[] =
	{
		{ TEXT("8 bit, small brush"), TSF_BGRA8, FLinearColor(0.25f, 0.25f, 0.25f, 1.0f), 0.2f },
		{ TEXT("8 bit, large brush"), TSF_BGRA8, FLinearColor(0.25f, 0.25f, 0.25f, 1.0f), 2.5f },
		{ TEXT("float above 1, small brush"), TSF_RGBA16F, FLinearColor(4.0f, 4.0f, 4.0f, 1.0f), 0.35f },
	};
	for (FCase const& Case : Cases)
	{
		FImage Images[2];
		for (int32 CullIndex = 0; CullIndex < 2; ++CullIndex)
		{
			CullTiles->Set(CullIndex == 1);
			Tests::FTestGeometryStorage Storage;
			const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(Size, 30.0f, 12.0f, Storage);
			UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
			UTexture2D* Texture = Tests::MakeTestTextureOfFormat(Size, Case.Format, Case.Fill, false);
			Tests::FTestPaintScene Scene(Mesh, Texture);
			if (!TestNotNull(TEXT("The fragmented mesh was built"), Mesh) || !TestNotNull(TEXT("The texture was made"), Texture) || !Scene.IsValid())
			{
				return false;
			}
			Scene.Component->SetWorldTransform(Transform);

			// From one quad to another across the grid, with dabs between quads and on their edges.
			FMeshPaintBrush Brush = Tests::MakeHardBrush(Case.Radius * Tests::GFragmentedQuadSize);
			Brush.PaintColor = FLinearColor::White;
			Brush.bOnlyFrontFacing = false;
			TArray<FMeshPaintDab> Dabs;
			constexpr int32 NumDabs = 23;
			for (int32 DabIndex = 0; DabIndex < NumDabs; ++DabIndex)
			{
				const double Alpha = (double)DabIndex / (double)(NumDabs - 1);
				const FVector Local = FMath::Lerp(FVector(1.5, 1.5, 0.0), FVector(6.5, 5.0, 0.0), Alpha) * Tests::GFragmentedQuadSize;
				FMeshPaintDab& Dab = Dabs.AddDefaulted_GetRef();
				Dab.Location = Transform.TransformPosition(Local);
				Dab.Normal = Transform.TransformVectorNoScale(FVector::UpVector);
			}
			Tests::RunStroke(Scene.Component, Brush, Dabs);
			Images[CullIndex] = Tests::GetSourceImage(Texture);
			UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
		}

		FImage Linear[2];
		Images[0].CopyTo(Linear[0], ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		Images[1].CopyTo(Linear[1], ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		const TArrayView64<FLinearColor> WithoutCull = Linear[0].AsRGBA32F();
		const TArrayView64<FLinearColor> WithCull = Linear[1].AsRGBA32F();
		if (!TestTrue(*FString::Printf(TEXT("%s: both strokes were committed at the size of the texture"), Case.Name), WithoutCull.Num() == (int64)Size.X * Size.Y && WithCull.Num() == WithoutCull.Num()))
		{
			return false;
		}
		int32 NumDifferent = 0;
		int32 NumPainted = 0;
		int32 NumWhite = 0;
		for (int64 TexelIndex = 0; TexelIndex < WithCull.Num(); ++TexelIndex)
		{
			NumDifferent += (WithCull[TexelIndex] == WithoutCull[TexelIndex]) ? 0 : 1;
			NumPainted += WithoutCull[TexelIndex].Equals(Case.Fill, 1.e-3f) ? 0 : 1;
			NumWhite += WithoutCull[TexelIndex].Equals(FLinearColor::White, 1.e-3f) ? 1 : 0;
		}
		TestTrue(*FString::Printf(TEXT("%s: the stroke paints texels"), Case.Name), NumPainted > 0);
		TestTrue(*FString::Printf(TEXT("%s: the stroke leaves most texels alone"), Case.Name), NumPainted < Size.X * Size.Y / 2);
		TestTrue(*FString::Printf(TEXT("%s: the hard brush paints texels white, whatever the source held"), Case.Name), NumWhite > 0);
		TestEqual(*FString::Printf(TEXT("%s: the stroke paints the same texture with the tile cull pass as without it"), Case.Name), NumDifferent, 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
