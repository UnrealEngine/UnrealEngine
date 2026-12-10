// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestCommon/Initialization.h"
#include "TestHarness.h"

THIRD_PARTY_INCLUDES_START
#include <catch2/matchers/catch_matchers_floating_point.hpp>
THIRD_PARTY_INCLUDES_END

#include "Containers/Array.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/RotationInternal.h"

#include <limits>

using namespace VerseSpatialMath;

namespace
{
	constexpr double RotationTolerance = 1e-6;

	void CheckLUF(const FVVector3& Actual, double Left, double Up, double Forward)
	{
		CHECK_THAT(Actual.Left, Catch::Matchers::WithinAbs(Left, RotationTolerance));
		CHECK_THAT(Actual.Up, Catch::Matchers::WithinAbs(Up, RotationTolerance));
		CHECK_THAT(Actual.Forward, Catch::Matchers::WithinAbs(Forward, RotationTolerance));
	}

	FQuat AddNoise(const FQuat& Quat, double DX, double DY, double DZ, double DW)
	{
		return FQuat(Quat.X + DX, Quat.Y + DY, Quat.Z + DZ, Quat.W + DW).GetNormalized();
	}
}

TEST_CASE("ToStableLUFEulerDegrees passes non-gimbal rotations through", "[AuthoredRotation]")
{
	CheckLUF(ToStableLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, 45.0, 20.0))), 30.0, 45.0, 20.0);
}

TEST_CASE("ToStableLUFEulerDegrees folds Forward into Left at gimbal", "[AuthoredRotation]")
{
	SECTION("Up -90 keeps Left + Forward")
	{
		CheckLUF(ToStableLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, -90.0, 20.0))), 50.0, -90.0, 0.0);
	}
	SECTION("Up +90 keeps Left - Forward")
	{
		CheckLUF(ToStableLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, 90.0, 20.0))), 10.0, 90.0, 0.0);
	}
	SECTION("noise on a clean Up -90 rotation no longer scrambles Left and Forward")
	{
		const FQuat Clean = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, -90.0, 0.0));
		CheckLUF(ToStableLUFEulerDegrees(AddNoise(Clean, 1e-15, -2e-15, 0.0, 0.0)), 0.0, -90.0, 0.0);
		CheckLUF(ToStableLUFEulerDegrees(AddNoise(Clean, -7e-16, 3e-16, 1e-16, -1e-16)), 0.0, -90.0, 0.0);
	}
}

TEST_CASE("ToPreferredLUFEulerDegrees", "[AuthoredRotation]")
{
	SECTION("shows Up beyond 90 without flipping Left and Forward")
	{
		CheckLUF(ToPreferredLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 120.0, 0.0))), 0.0, 120.0, 0.0);
		CheckLUF(ToPreferredLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, -120.0, 0.0))), 0.0, -120.0, 0.0);
		CheckLUF(ToPreferredLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(10.0, 150.0, -20.0))), 10.0, 150.0, -20.0);
	}
	SECTION("keeps the stable triple when its Left and Forward are smaller")
	{
		CheckLUF(ToPreferredLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, 45.0, 20.0))), 30.0, 45.0, 20.0);
	}
	SECTION("keeps Forward at 0 at gimbal")
	{
		CheckLUF(ToPreferredLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, -90.0, 20.0))), 50.0, -90.0, 0.0);
		CheckLUF(ToPreferredLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(170.0, 90.0, 0.0))), 170.0, 90.0, 0.0);
	}
}

TEST_CASE("IsSameRotation", "[AuthoredRotation]")
{
	const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(10.0, 30.0, 20.0));
	CHECK(IsSameRotation(Quat, Quat, 1e-9));
	CHECK(IsSameRotation(Quat, -Quat, 1e-9));
	CHECK_FALSE(IsSameRotation(Quat, MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(10.0, 31.0, 20.0)), 1e-9));
}

TEST_CASE("DoesLUFEulerMatchQuat rejects non-finite and degenerate input", "[AuthoredRotation]")
{
	const double Infinity = std::numeric_limits<double>::infinity();
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	CHECK_FALSE(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(0.0, Infinity, 0.0), FQuat::Identity));
	CHECK_FALSE(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(NaN, 0.0, 0.0), FQuat::Identity));
	CHECK_FALSE(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(0.0, 0.0, 0.0), FQuat(NaN, 0.0, 0.0, 1.0)));
	CHECK_FALSE(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(0.0, 0.0, 0.0), FQuat(0.0, 0.0, 0.0, 0.0)));
}

TEST_CASE("DoesLUFEulerMatchQuat", "[AuthoredRotation]")
{
	const FQuat Clean = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, -90.0, 0.0));
	CHECK(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(26.565051, -90.0, -26.565051), Clean));
	CHECK_FALSE(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(0.0, -90.0, -26.565051), Clean));
	CHECK(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(0.0, -90.0, 0.0), -Clean));
	CHECK(DoesLUFEulerMatchQuat(MakeLUFEulerDegrees(0.0, 390.0, 0.0), MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 30.0, 0.0))));
}

TEST_CASE("FindClosestEquivalentLUFEulerDegrees keeps user intent", "[AuthoredRotation]")
{
	SECTION("winding")
	{
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 30.0, 0.0));
		CheckLUF(FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(0.0, 385.0, 0.0)), 0.0, 390.0, 0.0);
	}
	SECTION("the |Up| > 90 branch")
	{
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, 120.0, 20.0));
		CheckLUF(FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(30.0, 118.0, 20.0)), 30.0, 120.0, 20.0);
	}
	SECTION("the reference's Left and Forward split at gimbal")
	{
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(30.0, -90.0, 20.0));
		CheckLUF(FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(30.0, -90.0, 20.0)), 30.0, -90.0, 20.0);
	}
	SECTION("a drag accumulates past 360")
	{
		FVVector3 Reference = MakeLUFEulerDegrees(0.0, 0.0, 0.0);
		for (int32 Step = 1; Step <= 4; ++Step)
		{
			Reference = FindClosestEquivalentLUFEulerDegrees(MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 100.0 * Step, 0.0)), Reference);
		}
		CheckLUF(Reference, 0.0, 400.0, 0.0);
	}
	SECTION("returns a reproducing triple in the gimbal band when the stable decomposition misses")
	{
		const double UpDegrees = 90.0 - FMath::RadiansToDegrees(1e-6);
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, UpDegrees, 20.0));
		CHECK(DoesLUFEulerMatchQuat(FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(-20.0, UpDegrees, 20.0)), Quat));
	}
	SECTION("picks the gimbal band split that keeps the reference's Forward")
	{
		const double UpDegrees = 90.0 - FMath::RadiansToDegrees(1e-6);
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, UpDegrees, 20.0));
		const FVVector3 Closest = FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(0.0, UpDegrees, 20.0));
		CHECK(DoesLUFEulerMatchQuat(Closest, Quat));
		CheckLUF(Closest, 0.0, UpDegrees, 20.0);
	}
	SECTION("a huge reference returns a triple that reproduces the quat")
	{
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(10.0, 30.0, 20.0));
		CHECK(DoesLUFEulerMatchQuat(FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(0.0, 1e20, 0.0)), Quat));
	}
	SECTION("an infinite reference returns a triple that reproduces the quat")
	{
		const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(10.0, 30.0, 20.0));
		CHECK(DoesLUFEulerMatchQuat(FindClosestEquivalentLUFEulerDegrees(Quat, MakeLUFEulerDegrees(0.0, std::numeric_limits<double>::infinity(), 0.0)), Quat));
	}
}

TEST_CASE("FindClosestEquivalentLUFEulerDegrees keeps Left and Forward at positive zero while Up sweeps 0 to 180 and back", "[AuthoredRotation]")
{
	TArray<double> UpSteps;
	for (int32 Up = 10; Up <= 180; Up += 10)
	{
		UpSteps.Add(Up);
	}
	for (int32 Up = 170; Up >= 0; Up -= 10)
	{
		UpSteps.Add(Up);
	}

	// A gizmo quaternion is never exact, so Left and Forward start with float residue around zero
	for (const double Residue : { 0.0, 3e-14, -3e-14 })
	{
		FVVector3 Previous = MakeLUFEulerDegrees(0.0, 0.0, 0.0);
		for (const double Up : UpSteps)
		{
			CAPTURE(Residue, Up);
			const FQuat Quat = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(Residue, Up, -Residue));
			const FVVector3 Result = FindClosestEquivalentLUFEulerDegrees(Quat, Previous);
			CHECK_THAT(Result.Up, Catch::Matchers::WithinAbs(Up, RotationTolerance));
			CHECK(Result.Left == 0.0);
			CHECK_FALSE(FMath::IsNegativeOrNegativeZero(Result.Left));
			CHECK(Result.Forward == 0.0);
			CHECK_FALSE(FMath::IsNegativeOrNegativeZero(Result.Forward));
			CHECK(DoesLUFEulerMatchQuat(Result, Quat));
			Previous = Result;
		}
	}
}

#if WITH_EDITORONLY_DATA
TEST_CASE("FVRotation equality ignores authored Euler", "[AuthoredRotation]")
{
	FVRotation A;
	FVRotation B;
	SetAuthoredEuler(A, MakeLUFEulerDegrees(0.0, 30.0, 0.0));
	SetAuthoredEuler(B, MakeLUFEulerDegrees(0.0, 390.0, 0.0));
	B.Quaternion = A.Quaternion;
	CHECK(A == B);
	CHECK(GetTypeHash(A) == GetTypeHash(B));
}

TEST_CASE("GetDisplayEulerDegrees", "[AuthoredRotation]")
{
	FVRotation Rotation;
	SECTION("shows valid authored Euler")
	{
		SetAuthoredEuler(Rotation, MakeLUFEulerDegrees(26.565051, -90.0, -26.565051));
		CheckLUF(GetDisplayEulerDegrees(Rotation), 26.565051, -90.0, -26.565051);
	}
	SECTION("falls back to the preferred decomposition when unset")
	{
		Rotation.Quaternion = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 120.0, 0.0));
		CheckLUF(GetDisplayEulerDegrees(Rotation), 0.0, 120.0, 0.0);
	}
	SECTION("ignores stale authored Euler")
	{
		SetAuthoredEuler(Rotation, MakeLUFEulerDegrees(0.0, 120.0, 0.0));
		Rotation.Quaternion = FQuat::Identity;
		CHECK_FALSE(HasValidAuthoredEuler(Rotation));
		CheckLUF(GetDisplayEulerDegrees(Rotation), 0.0, 0.0, 0.0);
	}
}

TEST_CASE("ClearAuthoredEulerIfStale", "[AuthoredRotation]")
{
	FVRotation Rotation;
	SetAuthoredEuler(Rotation, MakeLUFEulerDegrees(0.0, 390.0, 0.0));
	SECTION("keeps an Euler that produces the quaternion")
	{
		ClearAuthoredEulerIfStale(Rotation);
		REQUIRE(Rotation.AuthoredEulerDegrees.IsSet());
		CheckLUF(*Rotation.AuthoredEulerDegrees, 0.0, 390.0, 0.0);
	}
	SECTION("drops an Euler that does not")
	{
		Rotation.Quaternion = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 10.0, 0.0));
		ClearAuthoredEulerIfStale(Rotation);
		CHECK_FALSE(Rotation.AuthoredEulerDegrees.IsSet());
	}
}

TEST_CASE("SetAuthoredEulerClosestTo", "[AuthoredRotation]")
{
	FVRotation Rotation;
	SECTION("keeps winding")
	{
		Rotation.Quaternion = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 30.0, 0.0));
		SetAuthoredEulerClosestTo(Rotation, MakeLUFEulerDegrees(0.0, 385.0, 0.0));
		REQUIRE(Rotation.AuthoredEulerDegrees.IsSet());
		CheckLUF(*Rotation.AuthoredEulerDegrees, 0.0, 390.0, 0.0);
	}
	SECTION("keeps a quaternion no triple reproduces near gimbal lock")
	{
		SetAuthoredEuler(Rotation, MakeLUFEulerDegrees(0.0, 30.0, 0.0));
		Rotation.Quaternion = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, 90.0 - FMath::RadiansToDegrees(1e-6), 20.0));
		const FVVector3 Reference = MakeLUFEulerDegrees(0.0, 0.0, 0.0);
		// This input only exercises the reset branch while ToStableLUFEulerDegrees misses quats in the gimbal band
		if (DoesLUFEulerMatchQuat(FindClosestEquivalentLUFEulerDegrees(Rotation.Quaternion, Reference), Rotation.Quaternion))
		{
			WARN("A matching triple exists for the gimbal band input, so the reset branch is not reachable with it");
			return;
		}
		const FQuat Before = Rotation.Quaternion;
		SetAuthoredEulerClosestTo(Rotation, Reference);
		CHECK(FMemory::Memcmp(&Rotation.Quaternion, &Before, sizeof(FQuat)) == 0);
		CHECK_FALSE(Rotation.AuthoredEulerDegrees.IsSet());
	}
}
#endif // WITH_EDITORONLY_DATA
