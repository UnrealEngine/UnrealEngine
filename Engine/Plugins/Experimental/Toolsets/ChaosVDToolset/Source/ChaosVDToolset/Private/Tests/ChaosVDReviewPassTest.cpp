// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosVDRecording.h"
#include "ChaosVDToolsetShared.h"
#include "DataWrappers/ChaosVDProbeValues.h"
#include "DataWrappers/ChaosVDCharacterGroundConstraintDataWrappers.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Navigation/ChaosVDEventSearch.h"
#include "Series/ChaosVDSeriesPaths.h"
#include "Series/ChaosVDSeriesSources.h"
#include "Tests/ChaosVDTestRecordingBuilder.h"
#include "TraceSessionsManager.h"

namespace UE::ChaosVDToolset::Tests::ReviewPass
{
	constexpr int32 Solver = 1;
	constexpr int32 Character = 5;
	constexpr int32 Ground = 9;

	TArray<Series::FSourceFrame> WalkCharacter(FChaosVDRecording& Recording)
	{
		Series::FWalkRequest Request;
		Request.SolverId = Solver;
		Request.ParticleIndex = Character;

		TArray<Series::FSourceFrame> Frames;
		TArray<Series::FUndecodedEntry> Undecoded;
		Series::WalkFrames(Recording, Request, [&Frames](const Series::FSourceFrame& Frame) { Frames.Add(Frame); }, Undecoded);
		return Frames;
	}

	double NumberAt(const Series::FSourceFrame& Frame, const FString& Source, const FString& RelativePath)
	{
		const TSharedRef<FJsonObject>* Object = Frame.Sources.Find(Source);
		const TSharedPtr<FJsonValue> Value = Object ? Series::FindPathValue(*Object, RelativePath) : nullptr;
		return Value.IsValid() ? Value->AsNumber() : -1.0e9;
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

	UE::TraceBasedDebuggers::FTraceSessionDescriptor FileSession(const FString& Path)
	{
		UE::TraceBasedDebuggers::FTraceSessionDescriptor Session;
		Session.SessionName = Path;
		return Session;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewGroundConstraintRemovedTest,
	"ChaosVDToolset.Review.GroundConstraintRemoved",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewGroundConstraintRemovedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	Builder.AddFrame(Solver, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteParticle(Solver, Character, FVector::ZeroVector, FVector::ZeroVector);
	Builder.WriteGroundConstraint(Solver, Character, Ground);
	Builder.AddFrame(Solver, 1, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
	Builder.WriteParticle(Solver, Character, FVector::ZeroVector, FVector::ZeroVector);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	const TArray<Series::FSourceFrame> Frames = WalkCharacter(*Recording);
	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 2))
	{
		return false;
	}

	TestTrue(TEXT("The constraint is reported on the frame that recorded it"), Frames[0].Sources.Contains(TEXT("GroundConstraint")));
	TestFalse(TEXT("A frame without the character's constraint has none, since every step records them all"), Frames[1].Sources.Contains(TEXT("GroundConstraint")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewDestroyedParticleTest,
	"ChaosVDToolset.Review.DestroyedParticleDropsCarriedData",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewDestroyedParticleTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	FChaosVDProbeValues Probe;
	Probe.Add(TEXT("Speed"), 2.0);

	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	Builder.AddFrame(Solver, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteParticle(Solver, Character, FVector::ZeroVector, FVector::ZeroVector);
	Builder.WriteExtraData(Solver, Character, TEXT("Bag"), Probe);
	Builder.AddFrame(Solver, 1, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
	Builder.DestroyParticle(Solver, Character);
	Builder.AddFrame(Solver, 2, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	const TArray<Series::FSourceFrame> Frames = WalkCharacter(*Recording);
	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 3))
	{
		return false;
	}

	const FString Source = TEXT("ExtraData.Bag.ChaosVDProbeValues");
	TestTrue(TEXT("Extra data is reported while the particle lives"), Frames[0].Sources.Contains(Source));
	TestFalse(TEXT("Extra data is dropped on the frame the particle is destroyed"), Frames[1].Sources.Contains(Source));
	TestFalse(TEXT("Extra data stays dropped after the particle is destroyed"), Frames[2].Sources.Contains(Source));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewViewerSessionTest,
	"ChaosVDToolset.Review.ViewerShowsFile",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewViewerSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;
	using UE::TraceBasedDebuggers::FTraceSessionDescriptor;

	const FString File = TEXT("D:/Traces/client_1.utrace");

	const TArray<FTraceSessionDescriptor> Single = { FileSession(TEXT("D:\\Traces\\client_1.utrace")) };
	TestTrue(TEXT("The window shows the file it loaded, whatever the path separators"), Navigation::SessionsShowFile(Single, File));
#if PLATFORM_WINDOWS
	const TArray<FTraceSessionDescriptor> OtherCase = { FileSession(TEXT("d:/traces/Client_1.utrace")) };
	TestTrue(TEXT("Windows paths match whatever their case"), Navigation::SessionsShowFile(OtherCase, File));
#endif

	TestFalse(TEXT("An empty window shows no file"), Navigation::SessionsShowFile({}, File));

	const TArray<FTraceSessionDescriptor> Other = { FileSession(TEXT("D:/Traces/server_1.utrace")) };
	TestFalse(TEXT("A window showing another file does not show this one"), Navigation::SessionsShowFile(Other, File));

	const TArray<FTraceSessionDescriptor> Merged = { FileSession(File), FileSession(TEXT("D:/Traces/server_1.utrace")) };
	TestFalse(TEXT("A window merging several sessions does not show this file alone"), Navigation::SessionsShowFile(Merged, File));

	FTraceSessionDescriptor Live = FileSession(File);
	Live.bIsLiveSession = true;
	TestFalse(TEXT("A live session is not the file"), Navigation::SessionsShowFile({ Live }, File));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewFrameRangeTest,
	"ChaosVDToolset.Review.FrameRange",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewFrameRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Builder.AddFrame(Solver, Frame, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ Frame == 0);
	}
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	int32 First = INDEX_NONE;
	int32 Last = INDEX_NONE;
	FString Error;
	TestTrue(TEXT("The whole range resolves"), Inspection::ResolveFrameRange(*Recording, Solver, 0, -1, First, Last, Error));
	TestEqual(TEXT("First frame"), First, 0);
	TestEqual(TEXT("Last frame"), Last, 2);

	TestTrue(TEXT("An end past the last frame stops at the last frame"), Inspection::ResolveFrameRange(*Recording, Solver, 1, 50, First, Last, Error));
	TestEqual(TEXT("Clamped last frame"), Last, 2);

	TestFalse(TEXT("A start past the last frame is an error"), Inspection::ResolveFrameRange(*Recording, Solver, 5, -1, First, Last, Error));
	TestTrue(TEXT("The error gives the frame count"), Error.Contains(TEXT("3")));

	TestFalse(TEXT("An end before the start is an error"), Inspection::ResolveFrameRange(*Recording, Solver, 2, 1, First, Last, Error));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewParticleSpecTest,
	"ChaosVDToolset.Review.ParticleSpec",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewParticleSpecTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;

	FParticleCatalog Catalog;
	FParticleCatalogEntry& Box = Catalog.FindOrAdd(1).FindOrAdd(1);
	Box.SolverId = 1;
	Box.ParticleIndex = 1;
	Box.DebugName = TEXT("Box");
	FParticleCatalogEntry& Crate = Catalog.FindOrAdd(1).FindOrAdd(2);
	Crate.SolverId = 1;
	Crate.ParticleIndex = 2;
	Crate.DebugName = TEXT("Crate 1.5");

	FString Error;
	const FParticleCatalogEntry* ByIndex = Private::ResolveParticle(Catalog, TEXT("1"), INDEX_NONE, Error);
	TestTrue(TEXT("A whole number is a particle index"), ByIndex && ByIndex->ParticleIndex == 1);

	const FParticleCatalogEntry* ByName = Private::ResolveParticle(Catalog, TEXT("1.5"), INDEX_NONE, Error);
	TestTrue(TEXT("A decimal number is matched as a name, not truncated to an index"), ByName && ByName->ParticleIndex == 2);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewGroundConstraintLastSubstepTest,
	"ChaosVDToolset.Review.GroundConstraintLastSubstep",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewGroundConstraintLastSubstepTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	// Each substep records the whole constraint container again, so a frame holds one constraint per substep.
	constexpr int32 LastSubstepGround = 11;
	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	Builder.AddFrame(Solver, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteParticle(Solver, Character, FVector::ZeroVector, FVector::ZeroVector);
	Builder.WriteGroundConstraint(Solver, Character, Ground);
	Builder.WriteGroundConstraint(Solver, Character, LastSubstepGround);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	const TArray<Series::FSourceFrame> Frames = WalkCharacter(*Recording);
	if (!TestEqual(TEXT("One visit"), Frames.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The series reports the last substep's constraint"), NumberAt(Frames[0], TEXT("GroundConstraint"), TEXT("GroundParticleIndex")), static_cast<double>(LastSubstepGround));

	FChaosVDSolverFrameData FrameData;
	for (const int32 GroundIndex : { Ground, LastSubstepGround })
	{
		const TSharedPtr<FChaosVDCharacterGroundConstraint> Constraint = MakeShared<FChaosVDCharacterGroundConstraint>();
		Constraint->CharacterParticleIndex = Character;
		Constraint->GroundParticleIndex = GroundIndex;
		FrameData.RecordedCharacterGroundConstraints.Add(Constraint);
	}
	const TSharedPtr<FChaosVDCharacterGroundConstraint> Found = Navigation::FindCharacterGroundConstraint(FrameData, Character);
	TestTrue(TEXT("Navigation selects the last substep's constraint"), Found.IsValid() && Found->GroundParticleIndex == LastSubstepGround);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewRepeatedStageTest,
	"ChaosVDToolset.Review.RepeatedStageTakesLast",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewRepeatedStageTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	Builder.AddFrame(Solver, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteParticle(Solver, Character, FVector(0, 0, 1), FVector::ZeroVector, TEXT("Evolution End"));
	Builder.AddStage(Solver, TEXT("Evolution End"));
	Builder.WriteParticle(Solver, Character, FVector(0, 0, 2), FVector::ZeroVector, TEXT("Evolution End"));
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	Series::FWalkRequest Request;
	Request.SolverId = Solver;
	Request.ParticleIndex = Character;
	Request.Stage = TEXT("Evolution End");
	TArray<Series::FSourceFrame> Frames;
	TArray<Series::FUndecodedEntry> Undecoded;
	Series::WalkFrames(*Recording, Request, [&Frames](const Series::FSourceFrame& Frame) { Frames.Add(Frame); }, Undecoded);
	if (!TestEqual(TEXT("One visit"), Frames.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("A stage name that repeats across substeps gives its last occurrence"), NumberAt(Frames[0], TEXT("Particle"), TEXT("Pos.Z")), 2.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewShapeChannelTest,
	"ChaosVDToolset.Review.ShapeObjectChannel",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewShapeChannelTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	Builder.AddFrame(Solver, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteParticle(Solver, Character, FVector::ZeroVector, FVector::ZeroVector);
	Builder.WriteParticleShape(Solver, Character, 1ull << 3);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	const TArray<Series::FSourceFrame> Frames = WalkCharacter(*Recording);
	if (!TestEqual(TEXT("One visit"), Frames.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The particle source reads the shape's object channel from its channel mask"), NumberAt(Frames[0], TEXT("Particle"), TEXT("Shapes[0].FilterData.ObjectChannelIndex")), 3.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewEventBoolTextTest,
	"ChaosVDToolset.Review.EventBoolText",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewEventBoolTextTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;
	using namespace UE::ChaosVDToolset::Tests::ReviewPass;

	FTestRecordingBuilder Builder;
	Builder.AddSolver(Solver, /* bIsServer = */ true);
	const bool Grounded[] = { true, true, false, true };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Grounded); ++Index)
	{
		FChaosVDProbeValues Probe;
		Probe.Add(TEXT("bGrounded"), Grounded[Index]);
		Builder.AddFrame(Solver, Index, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ Index == 0);
		Builder.WriteExtraData(Solver, Character, TEXT("Mover"), Probe);
	}
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	Series::FWalkRequest Request;
	Request.SolverId = Solver;
	Request.ParticleIndex = Character;

	Navigation::FEventQuery Query;
	Query.Path = TEXT("ExtraData.Mover.ChaosVDProbeValues.Bools.bGrounded");

	Query.ToValue = TEXT("no");
	TestEqual(TEXT("no means false"), EventFrames(Navigation::FindEvents(*Recording, Request, Query, /* bComplete = */ true)), TArray<int32>({ 2 }));
	Query.ToValue = TEXT("On");
	TestEqual(TEXT("on means true"), EventFrames(Navigation::FindEvents(*Recording, Request, Query, /* bComplete = */ true)), TArray<int32>({ 3 }));
	Query.ToValue = TEXT("maybe");
	TestEqual(TEXT("Text that is not a bool matches no bool value"), EventFrames(Navigation::FindEvents(*Recording, Request, Query, /* bComplete = */ true)), TArray<int32>());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDReviewViewerReadyTest,
	"ChaosVDToolset.Review.ViewerReadyForFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDReviewViewerReadyTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;

	TestFalse(TEXT("No solver track yet"), Navigation::IsViewerReadyForFrame(INDEX_NONE, 0, 10));
	TestFalse(TEXT("The solver track has not reached the frame"), Navigation::IsViewerReadyForFrame(5, 5, 10));
	TestFalse(TEXT("No game track yet"), Navigation::IsViewerReadyForFrame(10, 5, INDEX_NONE));
	TestFalse(TEXT("The game track has no frame yet"), Navigation::IsViewerReadyForFrame(10, 5, 0));
	TestTrue(TEXT("Ready once both tracks have frames"), Navigation::IsViewerReadyForFrame(10, 5, 1));

	TestTrue(TEXT("An analyzed recording without game frames cannot be shown"), Navigation::RecordingCannotShowInViewer(0, /* bAnalysisComplete = */ true));
	TestFalse(TEXT("A recording still being analyzed may receive game frames"), Navigation::RecordingCannotShowInViewer(0, /* bAnalysisComplete = */ false));
	TestFalse(TEXT("A recording with game frames can be shown"), Navigation::RecordingCannotShowInViewer(3, /* bAnalysisComplete = */ true));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
