// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "BrownConradyDULensDistortionModelHandler.h"
#include "BrownConradyUDLensDistortionModelHandler.h"
#include "Camera/CameraActor.h"
#include "CameraCalibrationSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GlobalShader.h"
#include "LensDistortionSceneViewExtension.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PostProcess/LensDistortion.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLensDistortionRenderSnapshotTest,
	"VirtualProduction.CameraCalibration.BrownConrady.RenderStateSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FLensDistortionRenderSnapshotTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor)
		{
			World = Context.World();
			break;
		}
	}
	UCameraCalibrationSubsystem* Subsystem = GEngine->GetEngineSubsystem<UCameraCalibrationSubsystem>();
	if (!TestNotNull(TEXT("Editor world"), World) || !TestNotNull(TEXT("Camera calibration subsystem"), Subsystem))
	{
		return false;
	}
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	ACameraActor* Camera = World->SpawnActor<ACameraActor>(SpawnParameters);
	if (!TestNotNull(TEXT("Transient test camera"), Camera))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Subsystem->ClearLensDistortionSVEState(Camera);
		World->DestroyActor(Camera);
	};

	const TSharedPtr<FLensDistortionSceneViewExtension, ESPMode::ThreadSafe> Extension = Subsystem->GetSceneViewExtension();
	TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>(World));
	// RGBA32f supports linear-color readback on Vulkan as well as D3D.
	Target->InitCustomFormat(256, 256, PF_A32B32G32R32F, true);
	Target->UpdateResourceImmediate(true);

	auto CaptureInverseMap = [&](TArray<FLinearColor>& Pixels, bool bForwardDistorting)
	{
		bool bRendered = false;
		const uint32 CameraID = Camera->GetUniqueID();
		FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
		ENQUEUE_RENDER_COMMAND(LensDistortionSnapshotTest)(
			[Extension, CameraID, Resource, bForwardDistorting, &bRendered](FRHICommandListImmediate& RHICmdList)
			{
				FRDGBuilder GraphBuilder(RHICmdList);
				FLensDistortionLUT LUT;
				bRendered = Extension->RenderViewDistortionLUT(GraphBuilder, CameraID, LUT);
				if (bRendered)
				{
					FRDGTextureRef Output = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Resource->TextureRHI, TEXT("SnapshotTestReadback")));
					AddDrawTexturePass(GraphBuilder, GetGlobalShaderMap(GMaxRHIShaderPlatform),
						bForwardDistorting ? LUT.UndistortingDisplacementTexture : LUT.DistortingDisplacementTexture, Output, FRDGDrawTextureInfo());
				}
				GraphBuilder.Execute();
			});
		FlushRenderingCommands();
		if (!TestTrue(TEXT("Render the actual SVE distortion LUT"), bRendered))
		{
			return false;
		}
		FReadSurfaceDataFlags Flags(RCM_MinMax);
		Flags.SetLinearToGamma(false);
		return TestTrue(TEXT("Read back the SVE LUT"), Resource->ReadLinearColorPixels(Pixels, Flags))
			&& TestEqual(TEXT("Readback pixel count"), Pixels.Num(), 256 * 256);
	};

	for (bool bUD : { true, false })
	{
		TStrongObjectPtr<ULensDistortionModelHandlerBase> Handler(bUD
			? static_cast<ULensDistortionModelHandlerBase*>(NewObject<UBrownConradyUDLensDistortionModelHandler>(World))
			: static_cast<ULensDistortionModelHandlerBase*>(NewObject<UBrownConradyDULensDistortionModelHandler>(World)));
		FLensDistortionState First;
		First.DistortionInfo.Parameters = { -0.12f, 0.02f, 0, 0, 0, 0, 0.002f, -0.003f };
		First.FocalLengthInfo.FxFy = FVector2D(0.85, 1.15);
		First.ImageCenter.PrincipalPoint = FVector2D(0.47, 0.54);
		First.ImageCenter.DistortionOffset = FVector2D(0.08, -0.06);
		Handler->SetDistortionState(First);
		const float FirstOverscan = Handler->IsForwardDistorting()
			? Handler->ComputeOverscanFactor() : Handler->ComputeInverseOverscanFactor();
		FDisplacementMapBlendingParams BlendState;
		BlendState.States[0] = First;
		Subsystem->SetLensDistortionSVEState(Camera, BlendState, Handler.Get(), EDistortionRenderingMode::TemporalSuperResolution);

		TArray<FLinearColor> Before;
		if (!CaptureInverseMap(Before, Handler->IsForwardDistorting()))
		{
			return false;
		}
		FLensDistortionState Next = First;
		Next.ImageCenter.PrincipalPoint = FVector2D(0.65, 0.35);
		Next.ImageCenter.DistortionOffset = FVector2D(-0.07, 0.08);
		Handler->SetDistortionState(Next);
		const float NextOverscan = Handler->IsForwardDistorting()
			? Handler->ComputeOverscanFactor() : Handler->ComputeInverseOverscanFactor();
		TestTrue(TEXT("The next frame has a measurably different overscan"), FMath::Abs(NextOverscan - FirstOverscan) > 0.05f);

		// Model a game-thread update after publication but before render consumption.
		// The old proxy must remain self-contained: no live handler state may change its LUT.
		TArray<FLinearColor> After;
		if (!CaptureInverseMap(After, Handler->IsForwardDistorting()))
		{
			return false;
		}
		double MaximumDifference = 0.0;
		bool bFinite = true;
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			bFinite &= FMath::IsFinite(Before[Index].R) && FMath::IsFinite(Before[Index].G)
				&& FMath::IsFinite(After[Index].R) && FMath::IsFinite(After[Index].G);
			MaximumDifference = FMath::Max(MaximumDifference,
				static_cast<double>(FMath::Max(FMath::Abs(Before[Index].R - After[Index].R), FMath::Abs(Before[Index].G - After[Index].G))));
		}
		TestTrue(TEXT("Snapshot maps are finite"), bFinite);
		TestTrue(TEXT("Published render state is bit-identical after later handler changes"), MaximumDifference == 0.0);
		AddInfo(FString::Printf(TEXT("%s: frozen SVE map max difference %.9g"), bUD ? TEXT("UD") : TEXT("DU"), MaximumDifference));

		BlendState.States[0] = Next;
		Subsystem->SetLensDistortionSVEState(Camera, BlendState, Handler.Get(), EDistortionRenderingMode::TemporalSuperResolution);
		TArray<FLinearColor> Updated;
		if (!CaptureInverseMap(Updated, Handler->IsForwardDistorting()))
		{
			return false;
		}
		bool bChanged = false;
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			bChanged |= FMath::Abs(Before[Index].R - Updated[Index].R) > 1.e-4f
				|| FMath::Abs(Before[Index].G - Updated[Index].G) > 1.e-4f;
		}
		TestTrue(TEXT("Publishing the new state updates the map"), bChanged);
		Subsystem->ClearLensDistortionSVEState(Camera);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
