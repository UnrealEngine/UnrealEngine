// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Conformers/WrapConformerFarField.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

namespace UE::CharacterMeshConformer::Private::Tests
{
	constexpr float PositionTolerance = 1.0e-3f;

	/** Moves every point by the same rotation and translation. */
	static TArray<FVector3f> TransformPoints(TConstArrayView<FVector3f> InPoints, const FQuat& InRotation, const FVector& InTranslation)
	{
		TArray<FVector3f> Result;
		Result.Reserve(InPoints.Num());
		for (const FVector3f& Point : InPoints)
		{
			Result.Add(FVector3f(InRotation.RotateVector(FVector(Point)) + InTranslation));
		}
		return Result;
	}

	static TArray<int32> MakeSequentialIndices(int32 InNum)
	{
		TArray<int32> Indices;
		Indices.Reserve(InNum);
		for (int32 Index = 0; Index < InNum; ++Index)
		{
			Indices.Add(Index);
		}
		return Indices;
	}

	/** Checks the fit maps every listed source point onto its target point. */
	static bool TestFitMapsPoints(FAutomationTestBase& InTest, const FString& InWhat, const FWeightedRigidFit& InFit,
		TConstArrayView<FVector3f> InSource, TConstArrayView<FVector3f> InTarget, TConstArrayView<int32> InIndices)
	{
		float MaxError = 0.0f;
		for (const int32 PointIndex : InIndices)
		{
			MaxError = FMath::Max(MaxError, FVector3f::Distance(InFit.TransformPosition(InSource[PointIndex]), InTarget[PointIndex]));
		}
		return InTest.TestTrue(FString::Printf(TEXT("%s: fit maps source onto target (max error %f)"), *InWhat, MaxError), MaxError <= PositionTolerance);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWrapConformerRigidFitTest, "CharacterCreationTools.CharacterMeshConformer.WrapConformer.RigidFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWrapConformerRigidFitTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterMeshConformer::Private;
	using namespace UE::CharacterMeshConformer::Private::Tests;

	FRandomStream Random(1234);
	TArray<FVector3f> Source;
	for (int32 Index = 0; Index < 64; ++Index)
	{
		Source.Add(FVector3f(Random.FRandRange(-10.0f, 10.0f), Random.FRandRange(-10.0f, 10.0f), Random.FRandRange(150.0f, 170.0f)));
	}

	const FQuat Rotation = FQuat(FVector(0.3, -0.5, 0.8).GetSafeNormal(), FMath::DegreesToRadians(35.0));
	const FVector Translation(4.0, -2.5, 7.0);
	const TArray<int32> AllIndices = MakeSequentialIndices(Source.Num());

	// A rigidly moved point set is recovered exactly, which also proves the rotation is not transposed.
	{
		const TArray<FVector3f> Target = TransformPoints(Source, Rotation, Translation);
		TArray<float> Weights;
		Weights.Init(1.0f, Source.Num());

		FWeightedRigidFit Fit;
		if (TestTrue(TEXT("Rigid: fit succeeds"), ComputeWeightedRigidFit(Source, Target, AllIndices, Weights, Fit)))
		{
			TestFitMapsPoints(*this, TEXT("Rigid"), Fit, Source, Target, AllIndices);
		}
	}

	// Zero-weight points do not influence the fit, however far they moved.
	{
		TArray<FVector3f> Target = TransformPoints(Source, Rotation, Translation);
		TArray<float> Weights;
		Weights.Init(1.0f, Source.Num());
		TArray<int32> WeightedIndices;
		for (int32 Index = 0; Index < Source.Num(); ++Index)
		{
			if (Index % 4 == 0)
			{
				Target[Index] += FVector3f(50.0f, -80.0f, 30.0f);
				Weights[Index] = 0.0f;
			}
			else
			{
				WeightedIndices.Add(Index);
			}
		}

		FWeightedRigidFit Fit;
		if (TestTrue(TEXT("Weighted: fit succeeds"), ComputeWeightedRigidFit(Source, Target, AllIndices, Weights, Fit)))
		{
			TestFitMapsPoints(*this, TEXT("Weighted"), Fit, Source, Target, WeightedIndices);
		}
	}

	// A flat patch, as a small region of a driver mesh tends to be, still yields a rotation rather than a reflection.
	{
		TArray<FVector3f> FlatSource;
		for (const FVector3f& Point : Source)
		{
			FlatSource.Add(FVector3f(Point.X, Point.Y, 160.0f));
		}

		const TArray<FVector3f> Target = TransformPoints(FlatSource, Rotation, Translation);
		TArray<float> Weights;
		Weights.Init(1.0f, FlatSource.Num());

		FWeightedRigidFit Fit;
		if (TestTrue(TEXT("Flat: fit succeeds"), ComputeWeightedRigidFit(FlatSource, Target, AllIndices, Weights, Fit)))
		{
			TestFitMapsPoints(*this, TEXT("Flat"), Fit, FlatSource, Target, AllIndices);

			// Points off the patch move with it too, which a reflection would get wrong.
			const FVector3f OffPatch(1.0f, 2.0f, 170.0f);
			const FVector3f ExpectedOffPatch = FVector3f(Rotation.RotateVector(FVector(OffPatch)) + Translation);
			TestTrue(TEXT("Flat: points off the patch follow the rotation"), FVector3f::Distance(Fit.TransformPosition(OffPatch), ExpectedOffPatch) <= PositionTolerance);
		}
	}

	// Invalid input fails without touching the output.
	{
		const TArray<float> Weights = { 1.0f, 1.0f };
		const TArray<int32> TwoIndices = { 0, 1 };
		FWeightedRigidFit Fit;
		Fit.TargetCentroid = FVector(1.0, 2.0, 3.0);
		TestFalse(TEXT("Fewer than three weighted points fail"), ComputeWeightedRigidFit(Source, Source, TwoIndices, Weights, Fit));

		const TArray<int32> OutOfRange = { 0, 1, Source.Num() };
		const TArray<float> ThreeWeights = { 1.0f, 1.0f, 1.0f };
		TestFalse(TEXT("Out-of-range indices fail"), ComputeWeightedRigidFit(Source, Source, OutOfRange, ThreeWeights, Fit));
		TestFalse(TEXT("Mismatched weights fail"), ComputeWeightedRigidFit(Source, Source, AllIndices, ThreeWeights, Fit));
		TestEqual(TEXT("Failed fits leave the output unchanged"), Fit.TargetCentroid, FVector(1.0, 2.0, 3.0));
	}

	// Collinear or coincident points cannot determine the rotation about their line, so the fit refuses them.
	{
		TArray<FVector3f> LineSource;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			LineSource.Add(FVector3f(2.0f * Index, -1.0f * Index, 160.0f + 0.5f * Index));
		}

		const TArray<FVector3f> LineTarget = TransformPoints(LineSource, Rotation, Translation);
		const TArray<int32> LineIndices = MakeSequentialIndices(LineSource.Num());
		TArray<float> LineWeights;
		LineWeights.Init(1.0f, LineSource.Num());

		FWeightedRigidFit Fit;
		TestFalse(TEXT("Collinear points fail"), ComputeWeightedRigidFit(LineSource, LineTarget, LineIndices, LineWeights, Fit));

		const TArray<FVector3f> CoincidentSource = { Source[0], Source[0], Source[0] };
		const TArray<int32> CoincidentIndices = { 0, 1, 2 };
		const TArray<float> CoincidentWeights = { 1.0f, 1.0f, 1.0f };
		TestFalse(TEXT("Coincident points fail"), ComputeWeightedRigidFit(CoincidentSource, CoincidentSource, CoincidentIndices, CoincidentWeights, Fit));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWrapConformerWrapWeightTest, "CharacterCreationTools.CharacterMeshConformer.WrapConformer.WrapWeight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWrapConformerWrapWeightTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterMeshConformer::Private;

	TestEqual(TEXT("On the surface the wrap is used fully"), ComputeWrapWeight(0.0f, 1.0f, 3.0f), 1.0f);
	TestEqual(TEXT("At the inner distance the wrap is used fully"), ComputeWrapWeight(1.0f, 1.0f, 3.0f), 1.0f);
	TestEqual(TEXT("At the outer distance only the far field is used"), ComputeWrapWeight(3.0f, 1.0f, 3.0f), 0.0f);
	TestEqual(TEXT("Beyond the outer distance only the far field is used"), ComputeWrapWeight(10.0f, 1.0f, 3.0f), 0.0f);
	TestEqual(TEXT("Halfway the two are blended equally"), ComputeWrapWeight(2.0f, 1.0f, 3.0f), 0.5f, 1.0e-4f);

	float PreviousWeight = 1.0f;
	bool bIsMonotonic = true;
	for (float Distance = 1.0f; Distance <= 3.0f; Distance += 0.1f)
	{
		const float Weight = ComputeWrapWeight(Distance, 1.0f, 3.0f);
		bIsMonotonic &= Weight <= PreviousWeight;
		PreviousWeight = Weight;
	}
	TestTrue(TEXT("The weight falls monotonically with distance"), bIsMonotonic);

	TestEqual(TEXT("Equal distances switch sharply: inside"), ComputeWrapWeight(0.5f, 1.0f, 1.0f), 1.0f);
	TestEqual(TEXT("Equal distances switch sharply: outside"), ComputeWrapWeight(1.5f, 1.0f, 1.0f), 0.0f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
