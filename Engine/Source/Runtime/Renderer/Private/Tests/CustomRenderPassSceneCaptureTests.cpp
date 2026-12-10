// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "RenderTargetReadbackTestUtils.h"
#include "Tests/AutomationCommon.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Renderer::Tests::CustomRenderPassSceneCapture
{
	constexpr int32 NumFramesToRender = 10;

	struct FTestState
	{
		FAutomationTestBase* Test = nullptr;
		TWeakObjectPtr<ASceneCapture2D> Capture;
		TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
		int32 FramesRemaining = NumFramesToRender;
		bool bPreviousAllowRenderInMainRenderer = true;
	};

	/** Without this the capture renders with an independent renderer and the test would pass without exercising the custom render pass. */
	IConsoleVariable* GetAllowRenderInMainRendererCVar()
	{
		return IConsoleManager::Get().FindConsoleVariable(TEXT("r.SceneCapture.AllowRenderInMainRenderer"));
	}
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FVerifyCustomRenderPassSceneCaptureCommand, TSharedRef<UE::Renderer::Tests::CustomRenderPassSceneCapture::FTestState>, State);

bool FVerifyCustomRenderPassSceneCaptureCommand::Update()
{
	if (State->FramesRemaining > 0)
	{
		--State->FramesRemaining;
		return false;
	}

	FlushRenderingCommands();

	// Read back in the target's own 8-bit format; a float readback of a normalized 8-bit target is invalid on OpenGL ES.
	FTextureRenderTargetResource* Resource = State->RenderTarget->GameThread_GetRenderTargetResource();
	const TArray<FColor> Pixels = Resource ? UE::Renderer::Tests::ReadBackRenderTarget8Bit(*Resource) : TArray<FColor>();
	const bool bRead = Pixels.Num() > 0;
	// Any color channel, since the target may be RGBA or BGRA.
	const bool bAnyWritten = Pixels.ContainsByPredicate([](const FColor& Pixel)
	{
		return Pixel.R > 0 || Pixel.G > 0 || Pixel.B > 0;
	});

	State->Test->TestTrue(TEXT("Render target was read back"), bRead);
	State->Test->TestTrue(TEXT("Custom render pass wrote scene depth"), bAnyWritten);

	if (ASceneCapture2D* Capture = State->Capture.Get())
	{
		Capture->Destroy();
	}
	UE::Renderer::Tests::CustomRenderPassSceneCapture::GetAllowRenderInMainRendererCVar()->Set(State->bPreviousAllowRenderInMainRenderer, ECVF_SetByCode);
	return true;
}

/** A scene capture rendered by the main renderer as a custom render pass, whose family and view are built on the render thread. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCustomRenderPassSceneCaptureTest, "System.Renderer.CustomRenderPass.SceneCapture", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FCustomRenderPassSceneCaptureTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Tests::CustomRenderPassSceneCapture;

	UWorld* World = AutomationCommon::GetAnyGameWorld();
	if (!World)
	{
		AddError(TEXT("Needs a game world, run with -game"));
		return false;
	}

	TSharedRef<FTestState> State = MakeShared<FTestState>();
	State->Test = this;

	IConsoleVariable* AllowRenderInMainRenderer = GetAllowRenderInMainRendererCVar();
	State->bPreviousAllowRenderInMainRenderer = AllowRenderInMainRenderer->GetBool();
	AllowRenderInMainRenderer->Set(true, ECVF_SetByCode);

	State->RenderTarget.Reset(NewObject<UTextureRenderTarget2D>());
	// 8 bit, as some RHIs can only read back 8888 and 10:10:10:2 surfaces. Scene depth saturates, which still passes the written check.
	State->RenderTarget->RenderTargetFormat = RTF_RGBA8;
	State->RenderTarget->ClearColor = FLinearColor::Transparent;
	State->RenderTarget->InitAutoFormat(256, 256);
	State->RenderTarget->UpdateResourceImmediate(true);

	ASceneCapture2D* Capture = World->SpawnActor<ASceneCapture2D>();
	USceneCaptureComponent2D* CaptureComponent = Capture->GetCaptureComponent2D();
	CaptureComponent->bRenderInMainRenderer = true;
	CaptureComponent->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
	CaptureComponent->TextureTarget = State->RenderTarget.Get();
	CaptureComponent->bCaptureEveryFrame = true;
	State->Capture = Capture;

	ADD_LATENT_AUTOMATION_COMMAND(FVerifyCustomRenderPassSceneCaptureCommand(State));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
