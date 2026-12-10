// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MeshPaintCore.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintNaniteFallbackOverride.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSession.h"
#include "Misc/AutomationTest.h"
#include "Tests/MeshPaintGpuTestUtils.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "VT/VirtualTextureAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

// The objects the paint code makes for itself are transient and nothing else points at them. These tests check that they
// live exactly as long as what uses them: a garbage collection must not take them early, and must take them afterwards.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorkingTextureLifetimeTest, "Editor.MeshPainting.Gpu.ObjectLifetime.WorkingTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintWorkingTextureLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Subsystem = UMeshPaintGpuSubsystem::GetChecked();
	Subsystem.ReleaseAll();

	const TStrongObjectPtr<UTexture2D> Texture(Tests::MakeTestTexture(FIntPoint(16, 16), [](const int32 InX, const int32 InY) -> FColor
	{
		return FColor(128, 64, 32, 255);
	}));
	FGpuWorkingTexture* WorkingTexture = Subsystem.AcquireWorkingTexture(Texture.Get());
	if (!TestNotNull(TEXT("Working texture created"), WorkingTexture))
	{
		return false;
	}
	const TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget = WorkingTexture->RenderTarget.Get();
	TestTrue(TEXT("The working texture has a render target"), RenderTarget.IsValid());

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	// The read below goes through the render target.
	if (!TestTrue(TEXT("The render target survives a garbage collection while a stroke uses it"), RenderTarget.IsValid()))
	{
		return false;
	}
	{
		const TArray<FLinearColor> Texels = Subsystem.ReadRect(*WorkingTexture, FIntRect(0, 0, 16, 16));
		TestTrue(TEXT("The render target still holds the texture after the garbage collection"), Texels.Num() == 16 * 16 && Texels[0].Equals(FColor(128, 64, 32, 255).ReinterpretAsLinear(), 1.e-3f));
	}

	Subsystem.ReleaseWorkingTexture(WorkingTexture);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("The render target is kept between strokes"), RenderTarget.IsValid());

	Subsystem.ReleaseAll();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The render target is collected once the working texture is released"), RenderTarget.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewObjectsLifetimeTest, "Editor.MeshPainting.Gpu.ObjectLifetime.PreviewObjects", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewObjectsLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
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

	FMeshPaintBrush Brush;
	Brush.Radius = 30.0f;
	Brush.Strength = 0.5f;
	Brush.PaintColor = FLinearColor(1.0f, 0.2f, 0.0f, 1.0f);
	FMeshPaintDab Dab;
	Dab.Normal = FVector::UpVector;

	TWeakObjectPtr<UVirtualTextureAdapter> Adapter;
	TWeakObjectPtr<UTexture> Placeholder;
	{
		FMeshPaintSession Session;
		UMeshComponent* Components[] = { Scene.Component };
		Session.SetComponents(Components);
		{
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"), &Session);
			Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
			Stroke.UpdatePreview();
			Stroke.End();
		}

		Adapter = Cast<UVirtualTextureAdapter>(Scene.Component->MeshPaintTextureOverride);
		Placeholder = FMeshPaintPreviewState::FindOrAdd(Session).GetPlaceholderTexture();
		if (!TestTrue(TEXT("The preview made a virtual texture adapter"), Adapter.IsValid()) || !TestTrue(TEXT("The preview made a placeholder texture"), Placeholder.IsValid()))
		{
			return false;
		}

		// The component points at the adapter too. Without that, only the paint code keeps it.
		Scene.Component->SetMeshPaintTextureOverride(nullptr);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		TestTrue(TEXT("The adapter survives a garbage collection while the preview exists"), Adapter.IsValid());
		TestTrue(TEXT("The placeholder survives a garbage collection while the preview exists"), Placeholder.IsValid());

		Session.Tick();
		TestTrue(TEXT("A tick puts the same adapter back on the component"), Scene.Component->MeshPaintTextureOverride == Adapter.Get());
	}

	TestNull(TEXT("Ending the session removes the override"), Scene.Component->MeshPaintTextureOverride.Get());
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The adapter is collected once the last preview is gone"), Adapter.IsValid());
	TestFalse(TEXT("The placeholder is collected once the last preview is gone"), Placeholder.IsValid());

	Subsystem.ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintNaniteDuplicateLifetimeTest, "Editor.MeshPainting.Gpu.ObjectLifetime.NaniteDuplicate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintNaniteDuplicateLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	Tests::FTestGeometryStorage Storage;
	const TStrongObjectPtr<UStaticMesh> SourceMesh(Tests::MakeTestStaticMesh(Tests::MakeBoxGeometry(Storage), Tests::ETestMeshBuild::Nanite));
	if (!TestTrue(TEXT("A Nanite test mesh was built"), SourceMesh.IsValid() && SourceMesh->IsNaniteEnabled() && SourceMesh->GetRenderData() != nullptr))
	{
		return false;
	}

	TWeakObjectPtr<UStaticMesh> Duplicate;
	{
		FMeshPaintNaniteFallbackOverride Override;
		Override.SetOverriddenMeshes({ SourceMesh.Get() });
		Duplicate = FMeshPaintNaniteFallbackOverride::FindGeometryMesh(SourceMesh.Get());
		if (!TestTrue(TEXT("The override built a full detail duplicate"), Duplicate.IsValid() && Duplicate.Get() != SourceMesh.Get()))
		{
			return false;
		}

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		// The lookup reads the duplicate, so it is only made while the duplicate is alive.
		if (TestTrue(TEXT("The duplicate survives a garbage collection while the mesh is overridden"), Duplicate.IsValid()))
		{
			TestTrue(TEXT("The duplicate is still handed out after the garbage collection"), FMeshPaintNaniteFallbackOverride::FindGeometryMesh(SourceMesh.Get()) == Duplicate.Get());
		}
	}

	TestTrue(TEXT("Without an override the mesh is its own paint geometry"), FMeshPaintNaniteFallbackOverride::FindGeometryMesh(SourceMesh.Get()) == SourceMesh.Get());
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The duplicate is collected once the override is gone"), Duplicate.IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
