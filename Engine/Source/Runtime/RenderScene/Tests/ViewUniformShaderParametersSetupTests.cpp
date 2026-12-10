// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Math/PerspectiveMatrix.h"
#include "ViewMatrices.h"
#include "ViewUniformShaderParameters.h"
#include "ViewUniformShaderParametersSetup.h"

#include "TestHarness.h"

TEST_CASE("RenderScene::ViewUniformShaderParametersSetup::Common", "[RenderScene][Smoke]")
{
	const FIntRect ViewRect(0, 0, 640, 360);

	FViewMatrices::FMinimalInitializer Initializer;
	Initializer.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), 16.0f, 9.0f, 10.0f);
	Initializer.ViewOrigin = FVector(100.0, 200.0, 300.0);
	Initializer.ConstrainedViewRect = ViewRect;
	const FViewMatrices ViewMatrices(Initializer);

	FSetupViewUniformParametersInputs Inputs;
	Inputs.UnscaledViewRect = ViewRect;
	Inputs.WorldTimeSeconds = 10.0;
	Inputs.RealTimeSeconds = 20.0;
	Inputs.DeltaWorldTimeSeconds = 0.5f;
	Inputs.DeltaRealTimeSeconds = 0.25f;

	// The constructor reads global textures that only exist with an RHI, and the setup functions only write plain values.
	alignas(FViewUniformShaderParameters) uint8 Storage[sizeof(FViewUniformShaderParameters)] = {};
	FViewUniformShaderParameters& Parameters = *reinterpret_cast<FViewUniformShaderParameters*>(Storage);

	SetupCommonViewUniformBufferParameters(Parameters, ViewRect.Size(), 1 /*NumMSAASamples*/, ViewRect, ViewMatrices, ViewMatrices, Inputs);

	CHECK(Parameters.GameTime == 10.0f);
	CHECK(Parameters.PrevFrameGameTime == 9.5f);
	CHECK(Parameters.RealTime == 20.0f);
	CHECK(Parameters.PrevFrameRealTime == 19.75f);
	CHECK(Parameters.DeltaTime == 0.5f);

	CHECK(Parameters.ViewSizeAndInvSize == FVector4f(640.0f, 360.0f, 1.0f / 640.0f, 1.0f / 360.0f));
	CHECK(ViewMatrices.GetViewOrigin() == Initializer.ViewOrigin);
	CHECK(ViewMatrices.GetPreViewTranslation() == -Initializer.ViewOrigin);
	// The view rotation is identity, so translated world space is view space
	CHECK(Parameters.TranslatedWorldToClip == FMatrix44f(Initializer.ProjectionMatrix));
	CHECK(Parameters.ScreenPositionScaleBias == FVector4f(0.5f, -0.5f, 0.5f, 0.5f));
	CHECK(Parameters.CameraCut == 0);
	CHECK(Parameters.UnlitViewmodeMask == 0.0f);
	CHECK(Parameters.OutOfBoundsMask == 0.0f);

	Inputs.bUnlitViewmode = true;
	Inputs.bShowOutOfBoundsPixels = true;
	Inputs.bCameraCut = true;
	SetupCommonViewUniformBufferParameters(Parameters, ViewRect.Size(), 1 /*NumMSAASamples*/, ViewRect, ViewMatrices, ViewMatrices, Inputs);

	CHECK(Parameters.UnlitViewmodeMask == 1.0f);
	CHECK(Parameters.OutOfBoundsMask == 1.0f);
	CHECK(Parameters.CameraCut == 1);
}

#endif // WITH_LOW_LEVEL_TESTS
