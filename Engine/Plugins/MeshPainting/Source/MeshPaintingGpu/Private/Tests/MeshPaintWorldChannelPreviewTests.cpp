// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSession.h"
#include "MeshPaintWorldChannelStroke.h"
#include "Misc/AutomationTest.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests::WorldChannelPreview
{
	using namespace UE::MeshPaintingCore;

	/** 64 texels, 100 world units per texel. The clamp rect is texels 0 to 31 on both axes. */
	constexpr int32 TextureSize = 64;

	static FMeshPaintWorldChannelMapping MakeMapping()
	{
		FMeshPaintWorldChannelMapping Mapping;
		Mapping.UVToWorldScale = FVector2D(6400.0, 6400.0);
		Mapping.WorldToUVBias = FVector2D(0.25, 0.25);
		Mapping.ClampUVMin = FVector2D(0.0, 0.0);
		Mapping.ClampUVMax = FVector2D(0.5, 0.5);
		Mapping.bWriteGreen = true;
		return Mapping;
	}

	static FMeshPaintBrush MakeBrush()
	{
		FMeshPaintBrush Brush;
		Brush.Radius = 300.0f;
		Brush.Strength = 1.0f;
		Brush.Falloff = 1.0f;
		return Brush;
	}

	static FMeshPaintDab MakeDab()
	{
		FMeshPaintDab Dab;
		Dab.Location = FVector(50.0, 50.0, 0.0);
		Dab.Normal = FVector::UpVector;
		return Dab;
	}

	struct FWorldChannelScene
	{
		UTexture2D* Texture = nullptr;
		UMaterial* Material = nullptr;

		explicit FWorldChannelScene(const bool bInRuntimeVirtualTextureOutput = false)
		{
			Texture = MakeTestTexture(FIntPoint(TextureSize, TextureSize), [](const int32 InX, const int32 InY)
			{
				return FColor(0, 0, 0, 255);
			});
			FTestTextureSample Sample;
			Sample.Texture = Texture;
			Material = MakeTestMaterial({ Sample }, false, bInRuntimeVirtualTextureOutput);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelPreviewUploadTest, "Editor.MeshPainting.Gpu.WorldChannel.Preview.UploadsDirtyRect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelPreviewUploadTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests;
	using namespace UE::MeshPaintingGpu::Tests::WorldChannelPreview;
	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("No GPU backend on this RHI, skipped."));
		return true;
	}

	FWorldChannelScene Scene;
	FMeshPaintSession Session;
	FMeshPaintWorldChannelStroke Stroke(Scene.Texture, MakeMapping(), MakeBrush(), INVTEXT("Test"), &Session);
	Stroke.ApplyDabs({ MakeDab() }, EMeshPaintWorldChannelOp::Paint);
	Stroke.UpdatePreview();

	TestNotNull(TEXT("The texture has a preview with no component in the session"), FMeshPaintPreviewState::FindOrAdd(Session).FindPreviewTexture(Scene.Texture));
	TestNotNull(TEXT("The material samples the preview"), GetMaterialTextureOverride(Scene.Material, Scene.Texture));

	UMeshPaintGpuSubsystem& GpuSubsystem = UMeshPaintGpuSubsystem::GetChecked();
	FGpuWorkingTexture const* WorkingTexture = GpuSubsystem.FindWorkingTexture(Scene.Texture);
	if (!TestNotNull(TEXT("The texture has a working texture"), WorkingTexture))
	{
		Stroke.Cancel();
		return false;
	}

	const FIntRect Checked(8, 8, 26, 26);
	const TArray<FLinearColor> Texels = GpuSubsystem.ReadRect(*WorkingTexture, Checked);
	int32 NumWrong = 0;
	for (int32 Y = Checked.Min.Y; Y < Checked.Max.Y; ++Y)
	{
		for (int32 X = Checked.Min.X; X < Checked.Max.X; ++X)
		{
			const FVector Centre((X + 0.5) * 100.0 - 1600.0, (Y + 0.5) * 100.0 - 1600.0, 0.0);
			const float Expected = Stroke.Sample(Centre, 1);
			const float Actual = Texels[(Y - Checked.Min.Y) * Checked.Width() + (X - Checked.Min.X)].G;
			if (!FMath::IsNearlyEqual(Expected, Actual, 1.0f / 255.0f))
			{
				++NumWrong;
			}
		}
	}
	TestEqual(TEXT("The working texture matches the stroke"), NumWrong, 0);

	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelPreviewRVTTest, "Editor.MeshPainting.Gpu.WorldChannel.Preview.RVTBoundsFromWorldXY", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelPreviewRVTTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests;
	using namespace UE::MeshPaintingGpu::Tests::WorldChannelPreview;
	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("No GPU backend on this RHI, skipped."));
		return true;
	}

	FWorldChannelScene Scene(true);
	FMeshPaintSession Session;
	FMeshPaintWorldChannelStroke Stroke(Scene.Texture, MakeMapping(), MakeBrush(), INVTEXT("Test"), &Session);
	Stroke.ApplyDabs({ MakeDab() }, EMeshPaintWorldChannelOp::Paint);
	Stroke.UpdatePreview();

	FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);
	TestTrue(TEXT("A material writing to a runtime virtual texture invalidates it"), PreviewState.GetNumRuntimeVirtualTextureUpdates() > 0);
	const FBox Bounds = PreviewState.GetLastRuntimeVirtualTextureUpdate().WorldBounds;
	TestTrue(TEXT("The invalidated bounds hold the dab in XY"), Bounds.IsValid && Bounds.Min.X <= -250.0 && Bounds.Max.X >= 350.0 && Bounds.Min.Y <= -250.0 && Bounds.Max.Y >= 350.0);
	TestTrue(TEXT("The invalidated bounds have no height limit"), Bounds.Min.Z < -1.e6 && Bounds.Max.Z > 1.e6);
	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelPreviewFinishTest, "Editor.MeshPainting.Gpu.WorldChannel.Preview.ReleasedWhenStrokeEnds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelPreviewFinishTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests;
	using namespace UE::MeshPaintingGpu::Tests::WorldChannelPreview;
	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("No GPU backend on this RHI, skipped."));
		return true;
	}

	FWorldChannelScene Scene;
	FMeshPaintSession Session;
	UMeshPaintGpuSubsystem& GpuSubsystem = UMeshPaintGpuSubsystem::GetChecked();
	{
		FMeshPaintWorldChannelStroke Stroke(Scene.Texture, MakeMapping(), MakeBrush(), INVTEXT("Test"), &Session);
		Stroke.ApplyDabs({ MakeDab() }, EMeshPaintWorldChannelOp::Paint);
		Stroke.UpdatePreview();
		Stroke.Cancel();
	}
	FGpuWorkingTexture const* WorkingTexture = GpuSubsystem.FindWorkingTexture(Scene.Texture);
	if (TestNotNull(TEXT("The working texture stays for the preview"), WorkingTexture))
	{
		TestEqual(TEXT("A cancelled stroke lets go of the working texture"), WorkingTexture->UseCount, 0);
		TestTrue(TEXT("A cancelled stroke marks the working texture for a refresh from the source"), WorkingTexture->bStale);
	}

	{
		FMeshPaintWorldChannelStroke Stroke(Scene.Texture, MakeMapping(), MakeBrush(), INVTEXT("Test"), &Session);
		Stroke.ApplyDabs({ MakeDab() }, EMeshPaintWorldChannelOp::Paint);
		Stroke.UpdatePreview();
		Stroke.End();
	}
	WorkingTexture = GpuSubsystem.FindWorkingTexture(Scene.Texture);
	if (TestNotNull(TEXT("The working texture stays after a commit"), WorkingTexture))
	{
		TestEqual(TEXT("A committed stroke lets go of the working texture"), WorkingTexture->UseCount, 0);
	}
	Session.Tick();
	TestNotNull(TEXT("The preview stays up after the commit, showing the committed texture"), FMeshPaintPreviewState::FindOrAdd(Session).FindPreviewTexture(Scene.Texture));
	return true;
}

#endif
