// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CableComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::CableComponentTestLocals
{
	/** Registers a cable from the origin and returns where its particles start. */
	UCableComponent* AddCable(UWorld* World, TFunctionRef<void(UCableComponent&)> Setup, TArray<FVector>& OutPositions)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UCableComponent* Cable = NewObject<UCableComponent>(Actor);
		Setup(*Cable);
		Actor->SetRootComponent(Cable);
		Cable->RegisterComponent();
		Cable->GetCableParticleLocations(OutPositions);
		return Cable;
	}

	double GetMaxDistance(TConstArrayView<FVector> A, TConstArrayView<FVector> B)
	{
		double MaxDistance = 0.0;
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			MaxDistance = FMath::Max(MaxDistance, FVector::Dist(A[Index], B[Index]));
		}
		return MaxDistance;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCableComponentHangingStartTest, "System.Plugins.CableComponent.HangingStart", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FCableComponentHangingStartTest::RunTest(const FString& Parameters)
{
	using namespace UE::CableComponentTestLocals;

	FTestWorldWrapper WorldWrapper;
	UTEST_TRUE(TEXT("Create the test world"), WorldWrapper.CreateTestWorld(EWorldType::Game));

	struct FHangingCase
	{
		const TCHAR* Name;
		FVector End;
		float Length;
		FVector Force;
		float GravityScale;
	};
	const FHangingCase Cases[] =
	{
		{ TEXT("Level ends"), FVector(800, 0, 0), 1000.0f, FVector::ZeroVector, 1.0f },
		{ TEXT("End below start"), FVector(500, 600, -300), 1200.0f, FVector::ZeroVector, 1.0f },
		{ TEXT("End above start"), FVector(0, 300, 100), 400.0f, FVector::ZeroVector, 1.0f },
		{ TEXT("Almost taut"), FVector(800, 0, 0), 801.0f, FVector::ZeroVector, 1.0f },
		{ TEXT("Very slack"), FVector(20, 0, 0), 1000.0f, FVector::ZeroVector, 1.0f },
		{ TEXT("Sideways force"), FVector(800, 0, 0), 1000.0f, FVector(0, 700, 300), 1.0f },
		{ TEXT("Upwards gravity"), FVector(800, 0, 100), 1000.0f, FVector::ZeroVector, -1.0f },
	};
	for (const FHangingCase& Case : Cases)
	{
		constexpr int32 NumSegments = 40;
		TArray<FVector> Positions;
		AddCable(WorldWrapper.GetTestWorld(), [&Case](UCableComponent& Component)
			{
				Component.EndLocation = Case.End;
				Component.CableLength = Case.Length;
				Component.CableForce = Case.Force;
				Component.CableGravityScale = Case.GravityScale;
				Component.NumSegments = NumSegments;
			}, Positions);

		const FString Name(Case.Name);
		UTEST_EQUAL(Name + TEXT(": number of particles"), Positions.Num(), NumSegments + 1);
		TestEqual(Name + TEXT(": start"), Positions[0], FVector::ZeroVector);
		TestEqual(Name + TEXT(": end"), Positions.Last(), Case.End);

		double Length = 0.0;
		for (int32 Index = 1; Index < Positions.Num(); ++Index)
		{
			Length += FVector::Dist(Positions[Index - 1], Positions[Index]);
		}
		// The straight segments are a little shorter than the curve between their ends
		TestTrue(FString::Printf(TEXT("%s: length %f of %f"), Case.Name, Length, Case.Length), Length <= Case.Length + 0.01 && Length > 0.98 * Case.Length);

		// At rest, the pull on each inner particle is balanced by its two segments. So the tension across the pull is the same everywhere,
		// and the slope along the pull grows by the same amount from each segment to the next.
		const FVector Pull = (FVector(0, 0, WorldWrapper.GetTestWorld()->GetGravityZ()) * Case.GravityScale + Case.Force).GetSafeNormal();
		const FVector Across = (Case.End - (Case.End | Pull) * Pull).GetSafeNormal();
		double MinChange = UE_DOUBLE_BIG_NUMBER;
		double MaxChange = -UE_DOUBLE_BIG_NUMBER;
		double MaxOutOfPlane = 0.0;
		for (int32 Index = 1; Index < NumSegments; ++Index)
		{
			const FVector Before = Positions[Index] - Positions[Index - 1];
			const FVector After = Positions[Index + 1] - Positions[Index];
			const double Change = (Before | Pull) / (Before | Across) - (After | Pull) / (After | Across);
			MinChange = FMath::Min(MinChange, Change);
			MaxChange = FMath::Max(MaxChange, Change);
			MaxOutOfPlane = FMath::Max(MaxOutOfPlane, FMath::Abs(Positions[Index] | (Pull ^ Across)));
		}
		TestTrue(Name + TEXT(": hangs in the direction of the pull"), MinChange > 0.0);
		TestTrue(Name + TEXT(": stays in the plane of the pull"), MaxOutOfPlane < 0.001);
		if (Case.Length < 5.0 * Case.End.Size())
		{
			TestTrue(FString::Printf(TEXT("%s: forces are balanced (%f to %f)"), Case.Name, MinChange, MaxChange), MaxChange < 1.05 * MinChange);
		}
	}

	// With enough solver iterations to keep its length, a cable that starts at rest stays there
	{
		TArray<FVector> Before, After;
		UCableComponent* Cable = AddCable(WorldWrapper.GetTestWorld(), [](UCableComponent& Component)
			{
				Component.EndLocation = FVector(800, 0, 0);
				Component.CableLength = 1000.0f;
				Component.SolverIterations = 16;
			}, Before);
		double MaxDistance = 0.0;
		for (int32 Frame = 0; Frame < 300; ++Frame)
		{
			Cable->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
			Cable->GetCableParticleLocations(After);
			MaxDistance = FMath::Max(MaxDistance, GetMaxDistance(Before, After));
		}
		TestTrue(TEXT("The simulation runs"), MaxDistance > 0.0);
		TestTrue(FString::Printf(TEXT("The cable moves by at most %f"), MaxDistance), MaxDistance < 5.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCableComponentStraightStartTest, "System.Plugins.CableComponent.StraightStart", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FCableComponentStraightStartTest::RunTest(const FString& Parameters)
{
	using namespace UE::CableComponentTestLocals;

	FTestWorldWrapper WorldWrapper;
	UTEST_TRUE(TEXT("Create the test world"), WorldWrapper.CreateTestWorld(EWorldType::Game));
	const double GravityZ = WorldWrapper.GetTestWorld()->GetGravityZ();

	struct FStraightCase
	{
		const TCHAR* Name;
		TFunction<void(UCableComponent&)> Setup;
	};
	const FStraightCase Cases[] =
	{
		{ TEXT("Free start"), [](UCableComponent& Cable) { Cable.bAttachStart = false; } },
		{ TEXT("Free end"), [](UCableComponent& Cable) { Cable.bAttachEnd = false; } },
		{ TEXT("Collision"), [](UCableComponent& Cable) { Cable.bEnableCollision = true; } },
		{ TEXT("Taut"), [](UCableComponent& Cable) { Cable.CableLength = 800.0f; } },
		{ TEXT("Too short"), [](UCableComponent& Cable) { Cable.CableLength = 500.0f; } },
		{ TEXT("No length"), [](UCableComponent& Cable) { Cable.CableLength = 0.0f; } },
		{ TEXT("No gravity"), [](UCableComponent& Cable) { Cable.CableGravityScale = 0.0f; } },
		{ TEXT("Force cancels gravity"), [GravityZ](UCableComponent& Cable) { Cable.CableForce = FVector(0, 0, -GravityZ); } },
		{ TEXT("Vertical"), [](UCableComponent& Cable) { Cable.EndLocation = FVector(0, 0, -800); } },
		{ TEXT("Ends at the same point"), [](UCableComponent& Cable) { Cable.EndLocation = FVector::ZeroVector; } },
		{ TEXT("One segment"), [](UCableComponent& Cable) { Cable.NumSegments = 1; } },
	};
	for (const FStraightCase& Case : Cases)
	{
		TArray<FVector> Positions;
		const UCableComponent* NewCable = AddCable(WorldWrapper.GetTestWorld(), [&Case](UCableComponent& Cable)
			{
				Cable.EndLocation = FVector(800, 0, 0);
				Cable.CableLength = 1000.0f;
				Case.Setup(Cable);
			}, Positions);

		TArray<FVector> Line;
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			Line.Add(NewCable->EndLocation * (float(Index) / float(Positions.Num() - 1)));
		}
		TestTrue(FString::Printf(TEXT("%s: starts on a straight line"), Case.Name), GetMaxDistance(Positions, Line) < 1e-3);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
