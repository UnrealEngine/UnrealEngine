// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "PrimitiveViewRelevance.h"

#include "TestHarness.h"

TEST_CASE("RenderScene::PrimitiveViewRelevance::FromMaterialRelevance", "[RenderScene][PrimitiveViewRelevance]")
{
	FMaterialRelevance MaterialRelevance;
	MaterialRelevance.bMasked = true;
	MaterialRelevance.bUsesWorldPositionOffset = true;
	MaterialRelevance.ShadingModelMask = 0x5;
	MaterialRelevance.SubstrateUintPerPixel = 3;
	MaterialRelevance.bUsesFirstPersonInterpolation = true; // in the top bits of Raw

	FPrimitiveViewRelevance ViewRelevance;
	ViewRelevance.bDynamicRelevance = true;
	ViewRelevance.bShadowRelevance = true;
	MaterialRelevance.SetPrimitiveViewRelevance(ViewRelevance);

	// The material's bits replace the view relevance's material bits, including the default bOpaque.
	CHECK(ViewRelevance.bMasked);
	CHECK(ViewRelevance.bUsesWorldPositionOffset);
	CHECK(ViewRelevance.ShadingModelMask == 0x5);
	CHECK(ViewRelevance.SubstrateUintPerPixel == 3);
	CHECK(ViewRelevance.bUsesFirstPersonInterpolation);
	CHECK(!ViewRelevance.bOpaque);

	// The view's own bits are kept.
	CHECK(ViewRelevance.bDynamicRelevance);
	CHECK(ViewRelevance.bShadowRelevance);
	CHECK(ViewRelevance.bRenderInMainPass);
}

#endif // WITH_LOW_LEVEL_TESTS
