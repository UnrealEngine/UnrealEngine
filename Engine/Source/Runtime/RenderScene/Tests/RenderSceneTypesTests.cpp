// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreGlobals.h"
#include "DebugViewShaderMode.h"
#include "LightComponentId.h"
#include "RenderSceneUtils.h"

#include "TestHarness.h"

TEST_CASE("RenderScene::LightComponentId::GetNextId", "[RenderScene][Smoke]")
{
	const FLightComponentId Default;
	CHECK_FALSE(Default.IsValid());

	const FLightComponentId First = FLightComponentId::GetNextId();
	const FLightComponentId Second = FLightComponentId::GetNextId();
	CHECK(First.IsValid());
	CHECK(Second.IsValid());
	CHECK_FALSE(First == Second);
	CHECK(First < Second);
	CHECK(GetTypeHash(First) != GetTypeHash(Second));
}

TEST_CASE("RenderScene::DebugViewShaderMode::ToString", "[RenderScene][Smoke]")
{
	CHECK(FCString::Strcmp(DebugViewShaderModeToString(DVSM_None), TEXT("DVSM_None")) == 0);
	CHECK(FCString::Strcmp(DebugViewShaderModeToString(DVSM_QuadComplexity), TEXT("DVSM_QuadComplexity")) == 0);
	CHECK(FCString::Strcmp(DebugViewShaderModeToString(DVSM_SampledTextures), TEXT("DVSM_SampledTextures")) == 0);

	// Out of range values fall back to DVSM_None
	CHECK(FCString::Strcmp(DebugViewShaderModeToString(DVSM_MAX), TEXT("DVSM_None")) == 0);

	// Every mode below DVSM_MAX has its own name
	TSet<FString> Names;
	for (int32 Mode = DVSM_None; Mode < DVSM_MAX; ++Mode)
	{
		const FString Name = DebugViewShaderModeToString(EDebugViewShaderMode(Mode));
		CHECK(Name.StartsWith(TEXT("DVSM_")));
		bool bAlreadyInSet = false;
		Names.Add(Name, &bAlreadyInSet);
		CHECK_FALSE(bAlreadyInSet);
	}
	CHECK(Names.Num() == DVSM_MAX);
}

TEST_CASE("RenderScene::RenderSceneUtils::ShadingPath", "[RenderScene][Smoke]")
{
	CHECK(GetFeatureLevelShadingPath(ERHIFeatureLevel::ES3_1) == EShadingPath::Mobile);
	CHECK(GetFeatureLevelShadingPath(ERHIFeatureLevel::SM5) == EShadingPath::Deferred);
	CHECK(GetFeatureLevelShadingPath(ERHIFeatureLevel::SM6) == EShadingPath::Deferred);
}

TEST_CASE("RenderScene::RenderSceneUtils::DelayedRendererAction", "[RenderScene][Smoke]")
{
	FDelayedRendererAction Empty;
	CHECK_FALSE(Empty.HasDelayedFunction());
	CHECK_FALSE(Empty.HasBeenCalled());

	int32 UserData = 0;
	Empty.SetDelayedFunction([](FRHICommandListImmediate&, void*) {}, &UserData);
	CHECK(Empty.HasDelayedFunction());
	CHECK_FALSE(Empty.HasBeenCalled());
}

#endif // WITH_LOW_LEVEL_TESTS
