// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "RenderTargetReadbackTestUtils.h"
#include "Tests/AutomationCommon.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

/** An opaque unlit material drawn as a canvas tile (canvas tiles output emissive, so a lit material would draw black). The tile's view is not built by a scene renderer; run at ES3_1 as well to cover the mobile base pass. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCanvasMaterialTileTest, "System.Renderer.Canvas.MaterialTile", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FCanvasMaterialTileTest::RunTest(const FString& Parameters)
{
	UWorld* World = AutomationCommon::GetAnyGameWorld();
	if (!World)
	{
		AddError(TEXT("Needs a game world, run with -game"));
		return false;
	}

	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(NewObject<UTextureRenderTarget2D>());
	RenderTarget->RenderTargetFormat = RTF_RGBA8;
	RenderTarget->ClearColor = FLinearColor::Black;
	RenderTarget->InitAutoFormat(64, 64);
	RenderTarget->UpdateResourceImmediate(true);

	// The arrow (gizmo) material is unlit and opaque, and unlike the debug viewmode materials it is loaded on every platform.
	if (!GEngine->ArrowMaterial)
	{
		AddError(TEXT("GEngine->ArrowMaterial is not loaded"));
		return false;
	}

	TStrongObjectPtr<UMaterialInstanceDynamic> Material(UMaterialInstanceDynamic::Create(GEngine->ArrowMaterial, GetTransientPackage()));
	Material->SetVectorParameterValue(TEXT("GizmoColor"), FLinearColor::White);

	UKismetRenderingLibrary::DrawMaterialToRenderTarget(World, RenderTarget.Get(), Material.Get());
	FlushRenderingCommands();

	FTextureRenderTargetResource* Resource = RenderTarget->GameThread_GetRenderTargetResource();
	const TArray<FColor> Pixels = Resource ? UE::Renderer::Tests::ReadBackRenderTarget8Bit(*Resource) : TArray<FColor>();
	const bool bRead = Pixels.Num() > 0;
	const bool bAnyWritten = Pixels.ContainsByPredicate([](const FColor& Pixel)
	{
		return Pixel.R > 0 || Pixel.G > 0 || Pixel.B > 0;
	});

	TestTrue(TEXT("Render target was read back"), bRead);
	TestTrue(TEXT("Material tile was drawn"), bAnyWritten);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
