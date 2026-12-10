// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Misc/ScopeExit.h"
#include "RenderTarget.h"
#include "RHIResources.h"
#include "TestHarness.h"

// FRenderTarget moved from Engine to RenderCore for layer 1. This executable links RenderCore without Engine.
namespace UE::RenderTargetTests
{
	static constexpr float SRGBDisplayGamma = 2.2f;

	class FTestRenderTarget : public FRenderTarget
	{
	public:
		virtual FIntPoint GetSizeXY() const override { return FIntPoint(16, 8); }
	};

	class FLinearTestRenderTarget : public FTestRenderTarget
	{
	public:
		virtual float GetDisplayGamma() const override { return 1.0f; }
	};
}

TEST_CASE("RenderCore::RenderTarget::DefaultDisplayGamma", "[RenderCore][RenderTarget]")
{
	using namespace UE::RenderTargetTests;

	// Nothing else in this executable sets a gamma source
	ON_SCOPE_EXIT { FRenderTarget::SetDefaultDisplayGammaSource(nullptr); };

	FTestRenderTarget RenderTarget;
	float DisplayGamma = 1.8f;

	SECTION("Without a source the default is sRGB")
	{
		CHECK(RenderTarget.GetDisplayGamma() == SRGBDisplayGamma);
	}

	SECTION("Render targets that don't override the gamma read the source live")
	{
		FRenderTarget::SetDefaultDisplayGammaSource(&DisplayGamma);
		CHECK(RenderTarget.GetDisplayGamma() == 1.8f);
		DisplayGamma = 1.0f;
		CHECK(RenderTarget.GetDisplayGamma() == 1.0f);
	}

	SECTION("Render targets that override the gamma ignore the default")
	{
		FRenderTarget::SetDefaultDisplayGammaSource(&DisplayGamma);
		CHECK(FLinearTestRenderTarget().GetDisplayGamma() == 1.0f);
	}

	SECTION("A zero source reads as sRGB")
	{
		DisplayGamma = 0.0f;
		FRenderTarget::SetDefaultDisplayGammaSource(&DisplayGamma);
		CHECK(RenderTarget.GetDisplayGamma() == SRGBDisplayGamma);
	}
}

TEST_CASE("RenderCore::RenderTarget::NoTextureWithoutRHI", "[RenderCore][RenderTarget]")
{
	// A render target exists before, and without, its RHI texture; the base accessors return null instead of asserting
	UE::RenderTargetTests::FTestRenderTarget RenderTarget;
	CHECK(RenderTarget.GetSizeXY() == FIntPoint(16, 8));
	CHECK(!RenderTarget.GetRenderTargetTexture().IsValid());
	CHECK(!RenderTarget.GetShaderResourceTexture().IsValid());
	CHECK(!RenderTarget.GetRenderTargetUAV().IsValid());
}

#endif // WITH_LOW_LEVEL_TESTS
