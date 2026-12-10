// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestCommon/Initialization.h"
#include "TestHarness.h"

// TestHarness.h doesn't pull in matcher headers — include the floating-point matchers
// directly so CHECK_THAT + Catch::Matchers::WithinAbs resolve.
THIRD_PARTY_INCLUDES_START
#include <catch2/matchers/catch_matchers_floating_point.hpp>
THIRD_PARTY_INCLUDES_END

#include "SpatialMath/VerseScreenCoords.h"

// VerseScreenCoords is pure math: convert pixel positions to/from Scene Graph UI
// centimeters. The conversion ratio at base density is 96 / 2.54 = 37.7952755906 px/cm,
// multiplied by the supplied DeviceScaleFactor for per-client DPI.

namespace
{
	// Default tolerance for screen-space cm comparisons. Generous because 37.7952... is
	// irrational in binary float and values round-trip through a double reciprocal.
	constexpr double kTol = 1e-9;
}

TEST_CASE("VerseScreenCoords::PixelsPerCmAtBaseDensity is 96/2.54", "[VerseScreenCoords]")
{
	CHECK_THAT(VerseScreenCoords::PixelsPerCmAtBaseDensity,
		Catch::Matchers::WithinAbs(37.7952755905511811, 1e-12));
}

TEST_CASE("PixelsToCm at DeviceScaleFactor=1.0", "[VerseScreenCoords]")
{
	constexpr float DPI = 1.0f;

	SECTION("origin maps to all zeros")
	{
		const FVVector3 Result = VerseScreenCoords::PixelsToCm(FVector2D(0.0, 0.0), DPI);
		CHECK(Result.Forward == 0.0);
		CHECK(Result.Left == 0.0);
		CHECK(Result.Up == 0.0);
	}

	SECTION("positive pixel X lands on positive Left")
	{
		const FVVector3 Result = VerseScreenCoords::PixelsToCm(FVector2D(37.7952755905511811, 0.0), DPI);
		CHECK_THAT(Result.Left, Catch::Matchers::WithinAbs(1.0, kTol));
		CHECK(Result.Up == 0.0);
	}

	SECTION("positive pixel Y lands on negative Up (downward-is-negative convention)")
	{
		const FVVector3 Result = VerseScreenCoords::PixelsToCm(FVector2D(0.0, 37.7952755905511811), DPI);
		CHECK(Result.Left == 0.0);
		CHECK_THAT(Result.Up, Catch::Matchers::WithinAbs(-1.0, kTol));
	}

	SECTION("1920x1080 viewport size converts correctly")
	{
		const FVVector3 Result = VerseScreenCoords::PixelsToCm(FVector2D(1920.0, 1080.0), DPI);
		CHECK_THAT(Result.Left, Catch::Matchers::WithinAbs(50.8, kTol));    // 1920 / 37.7952755906 = 50.8 cm (exact)
		CHECK_THAT(Result.Up,   Catch::Matchers::WithinAbs(-28.575, kTol)); // -(1080 / 37.7952755906) = -28.575 cm (exact)
	}

	SECTION("Forward is always zero for screen coords")
	{
		const FVVector3 Result = VerseScreenCoords::PixelsToCm(FVector2D(500.0, 500.0), DPI);
		CHECK(Result.Forward == 0.0);
	}
}

TEST_CASE("PixelsToCm scales with DeviceScaleFactor", "[VerseScreenCoords]")
{
	const FVector2D Px(100.0, 50.0);

	SECTION("DPI=2 halves the cm value vs DPI=1")
	{
		const FVVector3 At1x = VerseScreenCoords::PixelsToCm(Px, 1.0f);
		const FVVector3 At2x = VerseScreenCoords::PixelsToCm(Px, 2.0f);
		CHECK_THAT(At2x.Left, Catch::Matchers::WithinAbs(At1x.Left * 0.5, kTol));
		CHECK_THAT(At2x.Up,   Catch::Matchers::WithinAbs(At1x.Up   * 0.5, kTol));
	}

	SECTION("DPI=0.5 doubles the cm value vs DPI=1")
	{
		const FVVector3 At1x    = VerseScreenCoords::PixelsToCm(Px, 1.0f);
		const FVVector3 AtHalfX = VerseScreenCoords::PixelsToCm(Px, 0.5f);
		CHECK_THAT(AtHalfX.Left, Catch::Matchers::WithinAbs(At1x.Left * 2.0, kTol));
		CHECK_THAT(AtHalfX.Up,   Catch::Matchers::WithinAbs(At1x.Up   * 2.0, kTol));
	}
}

TEST_CASE("PixelsToCm guards against zero DeviceScaleFactor", "[VerseScreenCoords]")
{
	// Degenerate case: DPI=0 would divide by zero. The function should fall back gracefully
	// (current impl passes pixel values through unscaled).
	const FVVector3 Result = VerseScreenCoords::PixelsToCm(FVector2D(100.0, 50.0), 0.0f);
	CHECK(FMath::IsFinite(Result.Left));
	CHECK(FMath::IsFinite(Result.Up));
	CHECK(FMath::IsFinite(Result.Forward));
}

TEST_CASE("CmToPixels is the inverse of PixelsToCm", "[VerseScreenCoords]")
{
	SECTION("known-good pair at DPI=1")
	{
		const FVVector3 Cm  = VerseScreenCoords::PixelsToCm(FVector2D(960.0, 540.0), 1.0f);
		const FVector2D Px  = VerseScreenCoords::CmToPixels(Cm, 1.0f);
		CHECK_THAT(Px.X, Catch::Matchers::WithinAbs(960.0, kTol));
		CHECK_THAT(Px.Y, Catch::Matchers::WithinAbs(540.0, kTol));
	}

	SECTION("round-trip at non-unit DPI preserves pixel values")
	{
		const FVector2D Original(1234.5, 678.9);
		const FVVector3 Cm   = VerseScreenCoords::PixelsToCm(Original, 1.5f);
		const FVector2D Back = VerseScreenCoords::CmToPixels(Cm, 1.5f);
		CHECK_THAT(Back.X, Catch::Matchers::WithinAbs(Original.X, kTol));
		CHECK_THAT(Back.Y, Catch::Matchers::WithinAbs(Original.Y, kTol));
	}

	SECTION("negative coordinates round-trip")
	{
		const FVector2D Original(-250.0, -100.0);
		const FVVector3 Cm   = VerseScreenCoords::PixelsToCm(Original, 1.0f);
		const FVector2D Back = VerseScreenCoords::CmToPixels(Cm, 1.0f);
		CHECK_THAT(Back.X, Catch::Matchers::WithinAbs(Original.X, kTol));
		CHECK_THAT(Back.Y, Catch::Matchers::WithinAbs(Original.Y, kTol));
	}
}

TEST_CASE("CmToPixels sign convention", "[VerseScreenCoords]")
{
	SECTION("positive Left maps to positive pixel X")
	{
		const FVector2D Px = VerseScreenCoords::CmToPixels(FVVector3{0.0, 1.0, 0.0}, 1.0f);
		CHECK_THAT(Px.X, Catch::Matchers::WithinAbs(37.7952755905511811, kTol));
		CHECK(Px.Y == 0.0);
	}

	SECTION("negative Up maps to positive pixel Y (matches downward-is-positive screen convention)")
	{
		const FVector2D Px = VerseScreenCoords::CmToPixels(FVVector3{0.0, 0.0, -1.0}, 1.0f);
		CHECK(Px.X == 0.0);
		CHECK_THAT(Px.Y, Catch::Matchers::WithinAbs(37.7952755905511811, kTol));
	}

	SECTION("Forward component is ignored by CmToPixels")
	{
		const FVector2D WithForward    = VerseScreenCoords::CmToPixels(FVVector3{999.0, 1.0, -2.0}, 1.0f);
		const FVector2D WithoutForward = VerseScreenCoords::CmToPixels(FVVector3{0.0,   1.0, -2.0}, 1.0f);
		CHECK(WithForward.X == WithoutForward.X);
		CHECK(WithForward.Y == WithoutForward.Y);
	}
}
