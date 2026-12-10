// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosVDRecording.h"
#include "DataWrappers/ChaosVDCharacterGroundConstraintDataWrappers.h"
#include "DataWrappers/ChaosVDProbeValues.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Navigation/ChaosVDEventSearch.h"
#include "Tests/ChaosVDTestRecordingBuilder.h"

namespace UE::ChaosVDToolset::Tests::Events
{
	constexpr int32 Solver = 1;
	constexpr int32 Particle = 5;
	const TCHAR* ModePath = TEXT("ExtraData.Mover.ChaosVDProbeValues.Names.Mode");
	const TCHAR* SpeedPath = TEXT("ExtraData.Mover.ChaosVDProbeValues.Scalars.Speed");

	struct FFrameSpec
	{
		const TCHAR* Mode;
		double Speed;
		bool bResim;
	};

	TSharedRef<FChaosVDRecording> MakeRecording(TConstArrayView<FFrameSpec> Frames)
	{
		FTestRecordingBuilder Builder;
		Builder.AddSolver(Solver, /* bIsServer = */ true);
		for (int32 Index = 0; Index < Frames.Num(); ++Index)
		{
			FChaosVDProbeValues Probe;
			Probe.Add(TEXT("Mode"), FName(Frames[Index].Mode));
			Probe.Add(TEXT("Speed"), Frames[Index].Speed);
			Builder.AddFrame(Solver, Index, INDEX_NONE, Frames[Index].bResim, /* bKeyFrame = */ Index == 0);
			Builder.WriteExtraData(Solver, Particle, TEXT("Mover"), Probe);
		}
		return Builder.Build();
	}

	Series::FWalkRequest Request()
	{
		Series::FWalkRequest WalkRequest;
		WalkRequest.SolverId = Solver;
		WalkRequest.ParticleIndex = Particle;
		return WalkRequest;
	}

	TArray<int32> EventFrames(const TSharedRef<FJsonObject>& Result)
	{
		TArray<int32> FrameNumbers;
		const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
		if (Result->TryGetArrayField(TEXT("Events"), Events))
		{
			for (const TSharedPtr<FJsonValue>& Event : *Events)
			{
				FrameNumbers.Add(static_cast<int32>(Event->AsObject()->GetNumberField(TEXT("SolverFrame"))));
			}
		}
		return FrameNumbers;
	}

	const FFrameSpec JumpAndLand[] =
	{
		{ TEXT("Walking"), 0.0, false },
		{ TEXT("Walking"), 0.0, false },
		{ TEXT("Falling"), 5.0, false },
		{ TEXT("Falling"), 10.0, false },
		{ TEXT("Walking"), 0.0, false },
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDEventSearchTransitionTest,
	"ChaosVDToolset.Navigation.Events.Transition",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDEventSearchTransitionTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests::Events;

	const TSharedRef<FChaosVDRecording> Recording = MakeRecording(JumpAndLand);

	Navigation::FEventQuery Jump;
	Jump.Path = ModePath;
	Jump.FromValue = TEXT("Walking");
	Jump.ToValue = TEXT("Falling");
	const TSharedRef<FJsonObject> JumpResult = Navigation::FindEvents(*Recording, Request(), Jump, /* bComplete = */ true);
	TestEqual(TEXT("Walking to Falling happens once, at frame 2"), EventFrames(JumpResult), TArray<int32>({ 2 }));

	const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
	if (JumpResult->TryGetArrayField(TEXT("Events"), Events) && Events->Num() == 1)
	{
		const TSharedPtr<FJsonObject> Event = (*Events)[0]->AsObject();
		TestEqual(TEXT("Value before"), Event->GetStringField(TEXT("Before")), FString(TEXT("Walking")));
		TestEqual(TEXT("Value after"), Event->GetStringField(TEXT("After")), FString(TEXT("Falling")));
	}

	Navigation::FEventQuery AnyChange;
	AnyChange.Path = ModePath;
	TestEqual(TEXT("Any change finds the jump and the landing"), EventFrames(Navigation::FindEvents(*Recording, Request(), AnyChange, /* bComplete = */ true)), TArray<int32>({ 2, 4 }));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDEventSearchResimTest,
	"ChaosVDToolset.Navigation.Events.ResimIgnoredByDefault",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDEventSearchResimTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests::Events;

	const FFrameSpec WithResim[] =
	{
		{ TEXT("Walking"), 0.0, false },
		{ TEXT("Falling"), 0.0, true },
		{ TEXT("Walking"), 0.0, false },
		{ TEXT("Falling"), 0.0, false },
	};
	const TSharedRef<FChaosVDRecording> Recording = MakeRecording(WithResim);

	Navigation::FEventQuery Jump;
	Jump.Path = ModePath;
	Jump.FromValue = TEXT("Walking");
	Jump.ToValue = TEXT("Falling");
	TestEqual(TEXT("A resimulated frame is not an event by default"), EventFrames(Navigation::FindEvents(*Recording, Request(), Jump, /* bComplete = */ true)), TArray<int32>({ 3 }));

	Jump.bIncludeResim = true;
	TestEqual(TEXT("Resimulated frames count when asked"), EventFrames(Navigation::FindEvents(*Recording, Request(), Jump, /* bComplete = */ true)), TArray<int32>({ 1, 3 }));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDEventSearchThresholdTest,
	"ChaosVDToolset.Navigation.Events.CrossesAbove",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDEventSearchThresholdTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests::Events;

	const TSharedRef<FChaosVDRecording> Recording = MakeRecording(JumpAndLand);

	Navigation::FEventQuery FirstMove;
	FirstMove.Path = SpeedPath;
	FirstMove.Kind = Navigation::EEventKind::CrossesAbove;
	FirstMove.Threshold = 1.0;
	TestEqual(TEXT("Speed rises above 1 at frame 2"), EventFrames(Navigation::FindEvents(*Recording, Request(), FirstMove, /* bComplete = */ true)), TArray<int32>({ 2 }));

	FirstMove.Kind = Navigation::EEventKind::CrossesBelow;
	TestEqual(TEXT("Speed falls below 1 at frame 4"), EventFrames(Navigation::FindEvents(*Recording, Request(), FirstMove, /* bComplete = */ true)), TArray<int32>({ 4 }));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDEventSearchUnknownPathTest,
	"ChaosVDToolset.Navigation.Events.UnknownPath",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDEventSearchUnknownPathTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests::Events;

	const TSharedRef<FChaosVDRecording> Recording = MakeRecording(JumpAndLand);

	Navigation::FEventQuery Query;
	Query.Path = TEXT("ExtraData.Mover.ChaosVDProbeValues.Names.Typo");
	FString Error;
	TestTrue(TEXT("A path that never resolves is an error, not zero events"), Navigation::FindEvents(*Recording, Request(), Query, /* bComplete = */ true)->TryGetStringField(TEXT("Error"), Error));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDFindGroundConstraintTest,
	"ChaosVDToolset.Navigation.GroundConstraint.FindByCharacter",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDFindGroundConstraintTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;

	FChaosVDSolverFrameData FrameData;
	for (const TPair<int32, int32>& CharacterAndGround : { TPair<int32, int32>(4, 1), TPair<int32, int32>(9, 7) })
	{
		TSharedPtr<FChaosVDCharacterGroundConstraint> Constraint = MakeShared<FChaosVDCharacterGroundConstraint>();
		Constraint->ConstraintIndex = FrameData.RecordedCharacterGroundConstraints.Num();
		Constraint->CharacterParticleIndex = CharacterAndGround.Key;
		Constraint->GroundParticleIndex = CharacterAndGround.Value;
		FrameData.RecordedCharacterGroundConstraints.Add(Constraint);
	}

	const TSharedPtr<FChaosVDCharacterGroundConstraint> Found = Navigation::FindCharacterGroundConstraint(FrameData, 9);
	if (TestTrue(TEXT("The character's constraint is found"), Found.IsValid()))
	{
		TestEqual(TEXT("Ground particle"), Found->GroundParticleIndex, 7);
		TestEqual(TEXT("Constraint index"), Found->ConstraintIndex, 1);
	}
	TestFalse(TEXT("A particle that is only ground has no constraint as a character"), Navigation::FindCharacterGroundConstraint(FrameData, 7).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDFramingLocationTest,
	"ChaosVDToolset.Navigation.Camera.FramingLocation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDFramingLocationTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;

	const FBox Bounds(FVector(50.0, -50.0, -50.0), FVector(150.0, 50.0, 50.0));
	constexpr double FovDegrees = 90.0;
	const FVector Location = Navigation::ComputeFramingLocation(Bounds, FVector(2.0, 0.0, 0.0), FovDegrees);

	TestTrue(TEXT("The camera looks along the direction at the center"), FMath::IsNearlyZero(Location.Y) && FMath::IsNearlyZero(Location.Z) && Location.X < 100.0);
	const double Distance = 100.0 - Location.X;
	const double Radius = Bounds.GetExtent().Size();
	TestTrue(TEXT("The bounds fit in the field of view"), Distance * FMath::Sin(FMath::DegreesToRadians(FovDegrees * 0.5)) >= Radius);
	TestTrue(TEXT("The camera is not far beyond the fit distance"), Distance * FMath::Sin(FMath::DegreesToRadians(FovDegrees * 0.5)) <= Radius * 1.5);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
