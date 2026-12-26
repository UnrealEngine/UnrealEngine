// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Curve/CurveUtil.h"
#include "Generators/SweepGenerator.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SweepGeneratorTestLocals
{
	using namespace UE::Geometry;

	constexpr int32 SectionVertices = 4;

	/** Sweeps a unit square whose first corner lies on the X axis of the cross section frame. */
	void Sweep(FGeneralizedCylinderGenerator& Generator, const TArray<FVector3d>& Path, const FFrame3d& InitialFrame)
	{
		Generator.CrossSection = FPolygon2d({ FVector2d(1, 0), FVector2d(0, 1), FVector2d(-1, 0), FVector2d(0, -1) });
		Generator.Path = Path;
		Generator.InitialFrame = InitialFrame;
		Generator.Generate();
	}

	/** The X axis of the cross section frame at a path point, read back from the generated vertices. */
	FVector3d GetSectionX(const FGeneralizedCylinderGenerator& Generator, int32 PathIdx)
	{
		return Generator.Vertices[PathIdx * SectionVertices] - Generator.Path[PathIdx];
	}

	/** True if every cross section is finite and keeps its size. */
	bool AreSectionsValid(const FGeneralizedCylinderGenerator& Generator)
	{
		for (int32 PathIdx = 0; PathIdx < Generator.Path.Num(); ++PathIdx)
		{
			for (int32 SubIdx = 0; SubIdx < SectionVertices; ++SubIdx)
			{
				const FVector3d Offset = Generator.Vertices[PathIdx * SectionVertices + SubIdx] - Generator.Path[PathIdx];
				if (!FMath::IsNearlyEqual(Offset.Length(), 1.0, 1e-6))
				{
					return false;
				}
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSweepGeneratorCoilTwistTest, "System.GeometryCore.SweepGenerator.CoilTwist", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSweepGeneratorCoilTwistTest::RunTest(const FString& Parameters)
{
	using namespace UE::SweepGeneratorTestLocals;

	constexpr double Radius = 100.0;
	constexpr int32 Turns = 2;

	const TPair<int32, double> StepsAndToleranceInDeg[] = { { 8, 1.0 }, { 16, 0.06 }, { 32, 0.004 } };
	for (const TPair<int32, double>& StepsAndTolerance : StepsAndToleranceInDeg)
	{
		const int32 StepsPerTurn = StepsAndTolerance.Key;
		for (double Pitch : { 20.0, 100.0, 200.0, 400.0, -200.0 })
		{
			// One extra point at each end, so that the compared points have neighbors on both sides
			TArray<FVector3d> Path;
			for (int32 Step = -1; Step <= Turns * StepsPerTurn + 1; ++Step)
			{
				const double Angle = UE_DOUBLE_TWO_PI * Step / StepsPerTurn;
				Path.Emplace(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), Pitch * Angle / UE_DOUBLE_TWO_PI);
			}

			FGeneralizedCylinderGenerator Generator;
			Sweep(Generator, Path, FFrame3d(Path[0]));

			// The tangent is the same after whole turns, so the two sections can be compared directly.
			// Without twist, the frame turns by 2 pi * (height / arc length) per turn against the coil.
			const FVector3d Tangent = Normalized(Path[2] - Path[0]);
			const FVector3d Start = GetSectionX(Generator, 1);
			const FVector3d End = GetSectionX(Generator, 1 + Turns * StepsPerTurn);
			const double Angle = FMath::Atan2(Tangent.Dot(Start.Cross(End)), Start.Dot(End));
			const double Expected = -UE_DOUBLE_TWO_PI * Turns * Pitch / FMath::Sqrt(FMath::Square(UE_DOUBLE_TWO_PI * Radius) + FMath::Square(Pitch));
			const double ErrorInDeg = FMath::Abs(FMath::RadiansToDegrees(FMath::UnwindRadians(Angle - Expected)));

			TestTrue(FString::Printf(TEXT("Twist error of %f degrees with %d steps per turn and pitch %.0f is within %.3f"), ErrorInDeg, StepsPerTurn, Pitch, StepsAndTolerance.Value),
				ErrorInDeg <= StepsAndTolerance.Value);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSweepGeneratorPlanarPathTest, "System.GeometryCore.SweepGenerator.PlanarPath", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSweepGeneratorPlanarPathTest::RunTest(const FString& Parameters)
{
	using namespace UE::SweepGeneratorTestLocals;

	// On planar paths, and so on straight ones, an axis that starts along the normal of the plane stays there
	const FFrame3d Plane(FVector3d(10, 20, 30), FQuaterniond(FVector3d(0, 0, 1), Normalized(FVector3d(1, 2, 3))));
	for (double Height : { 0.0, 50.0 })
	{
		TArray<FVector3d> Path;
		for (int32 Step = 0; Step <= 40; ++Step)
		{
			Path.Add(Plane.FromFramePoint(FVector3d(10.0 * Step, Height * FMath::Sin(0.4 * Step), 0)));
		}

		const FVector3d Tangent = Normalized(Path[1] - Path[0]);
		FGeneralizedCylinderGenerator Generator;
		Sweep(Generator, Path, FFrame3d(Path[0], Plane.Z(), Tangent.Cross(Plane.Z()), Tangent));

		double MaxError = 0;
		for (int32 PathIdx = 0; PathIdx < Path.Num(); ++PathIdx)
		{
			MaxError = FMath::Max(MaxError, Distance(GetSectionX(Generator, PathIdx), Plane.Z()));
		}
		TestTrue(FString::Printf(TEXT("Cross section stays aligned with the plane at height %.0f"), Height), MaxError < 1e-9);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSweepGeneratorDegeneratePathTest, "System.GeometryCore.SweepGenerator.DegeneratePath", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSweepGeneratorDegeneratePathTest::RunTest(const FString& Parameters)
{
	using namespace UE::SweepGeneratorTestLocals;

	struct FNamedPath
	{
		const TCHAR* Name;
		TArray<FVector3d> Points;
	};
	const FNamedPath Paths[] =
	{
		{ TEXT("Two points"), { FVector3d(0, 0, 0), FVector3d(10, 20, 30) } },
		{ TEXT("Repeated points"), { FVector3d(0, 0, 0), FVector3d(0, 0, 0), FVector3d(50, 0, 10), FVector3d(50, 0, 10), FVector3d(50, 0, 10), FVector3d(60, 40, 0), FVector3d(60, 40, 0) } },
		{ TEXT("All points equal"), { FVector3d(1, 2, 3), FVector3d(1, 2, 3), FVector3d(1, 2, 3) } },
		{ TEXT("Path that turns back on itself"), { FVector3d(0, 0, 0), FVector3d(50, 0, 0), FVector3d(100, 0, 0), FVector3d(50, 0, 0), FVector3d(0, 0, 0), FVector3d(0, 50, 20) } },
	};
	for (const FNamedPath& Path : Paths)
	{
		FGeneralizedCylinderGenerator Generator;
		Sweep(Generator, Path.Points, FFrame3d(Path.Points[0]));
		TestTrue(Path.Name, AreSectionsValid(Generator));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSweepGeneratorExplicitFramesTest, "System.GeometryCore.SweepGenerator.ExplicitFrames", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSweepGeneratorExplicitFramesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SweepGeneratorTestLocals;

	// Frames that are given explicitly and already follow the tangents are used as they are
	TArray<FVector3d> Path;
	for (int32 Step = 0; Step < 20; ++Step)
	{
		Path.Emplace(100.0 * FMath::Cos(0.4 * Step), 100.0 * FMath::Sin(0.4 * Step), 15.0 * Step);
	}
	for (bool bAlignFrames : { false, true })
	{
		FGeneralizedCylinderGenerator Generator;
		Generator.bAlignFramesToSampledTangents = bAlignFrames;
		for (int32 PathIdx = 0; PathIdx < Path.Num(); ++PathIdx)
		{
			FVector3d ToPrev, ToNext;
			CurveUtil::GetVectorsToPrevNext<double, FVector3d>(Path, PathIdx, ToPrev, ToNext, true, false);
			FFrame3d Frame(Path[PathIdx], Normalized(ToNext - ToPrev));
			Frame.Rotate(FQuaterniond(Frame.Z(), 0.7 * PathIdx, false));
			Generator.PathFrames.Add(Frame);
		}
		Sweep(Generator, Path, FFrame3d(Path[0]));

		double MaxError = 0;
		for (int32 PathIdx = 0; PathIdx < Path.Num(); ++PathIdx)
		{
			MaxError = FMath::Max(MaxError, Distance(GetSectionX(Generator, PathIdx), Generator.PathFrames[PathIdx].X()));
		}
		TestTrue(FString::Printf(TEXT("Explicit frames are kept (align to tangents: %d)"), bAlignFrames), MaxError < 1e-9);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
