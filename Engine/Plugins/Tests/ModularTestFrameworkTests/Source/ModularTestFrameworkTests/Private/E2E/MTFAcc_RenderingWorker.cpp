// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFAcc_RenderingWorker.h"

#include "E2E/MTFEnv.h"
#include "E2E/MTFOpMacros.h"
#include "E2E/MTFRoles.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "ModularTestLog.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

void UMTFAcc_RenderingWorkerSuite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient().WithRendering();
	Builder.RequireBackend(EMTFBackend::MultiProcess);
}

TSubclassOf<UModularTestSuite> UMTFAcc_RenderingWorkerHasLiveViewport::GetTestSuite_Implementation() const
{
	return UMTFAcc_RenderingWorkerSuite::StaticClass();
}

void UMTFAcc_RenderingWorkerHasLiveViewport::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	TEST_REQUIRE_TRUE(TEXT("Server ready and client connected"), Env->TickUntilRolesReady());

	// A -NullRHI worker never builds a game viewport at all, so the poll can only settle on a worker that came up with a real RHI.
	const bool bViewportSized = Env->TickUntilInline(Client, MTF_OP(TEXT("RenderingWorkerViewportSized")), [](UWorld* World) -> bool
	{
		const UGameViewportClient* ViewportClient = World != nullptr ? World->GetGameViewport() : nullptr;
		const FViewport* Viewport = ViewportClient != nullptr ? ViewportClient->Viewport : nullptr;

		return Viewport != nullptr && Viewport->GetSizeXY().GetMin() > 0;
	});

	TEST_REQUIRE_TRUE(TEXT("Rendering client reports a sized game viewport"), bViewportSized);

	const bool bReadBackbuffer = Client->RunInline(MTF_OP(TEXT("RenderingWorkerReadsBackbuffer")), [](UWorld* World) -> bool
	{
		TEST_ASSERT_TRUE(TEXT("Worker came up with a real RHI"), FApp::CanEverRender());

		UGameViewportClient* ViewportClient = World != nullptr ? World->GetGameViewport() : nullptr;
		FViewport* Viewport = ViewportClient != nullptr ? ViewportClient->Viewport : nullptr;

		TEST_ASSERT_VALID(TEXT("Worker owns a game viewport client"), ViewportClient);

		if (Viewport == nullptr)
		{
			TEST_ASSERT_TRUE(TEXT("Game viewport client owns a viewport"), false);
			return false;
		}

		const FIntPoint ViewportSize = Viewport->GetSizeXY();

		TArray<FColor> Pixels;
		const bool bReadPixels = Viewport->ReadPixels(Pixels);

		UE_LOGF(LogModularTest, Log, "Rendering worker viewport is %dx%d; backbuffer readback returned %d pixel(s)", ViewportSize.X, ViewportSize.Y, Pixels.Num());

		TEST_ASSERT_TRUE(TEXT("Backbuffer readback succeeded"), bReadPixels);
		TEST_ASSERT_EQUAL_INT(TEXT("Readback covers the whole viewport"), Pixels.Num(), ViewportSize.X * ViewportSize.Y);

		return bReadPixels && Pixels.Num() == ViewportSize.X * ViewportSize.Y;
	});

	TEST_ASSERT_TRUE(TEXT("Rendering worker produced a full backbuffer readback"), bReadBackbuffer);
}
