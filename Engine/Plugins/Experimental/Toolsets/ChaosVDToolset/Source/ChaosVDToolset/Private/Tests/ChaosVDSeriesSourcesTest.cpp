// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataWrappers/ChaosVDProbeValues.h"
#include "Dom/JsonObject.h"
#include "Series/ChaosVDSeriesPaths.h"
#include "Series/ChaosVDSeriesSources.h"
#include "Tests/ChaosVDTestRecordingBuilder.h"

namespace UE::ChaosVDToolset::Tests
{
	constexpr int32 TestSolverId = 1;
	constexpr int32 TestParticle = 5;

	/** Frames 0..3; the particle is written at frames 1 (Z 10, one shape) and 3 (Z 20). */
	TSharedRef<FChaosVDRecording> MakeCarryForwardRecording()
	{
		FTestRecordingBuilder Builder;
		Builder.AddSolver(TestSolverId, /* bIsServer = */ true);
		Builder.AddFrame(TestSolverId, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
		Builder.AddFrame(TestSolverId, 1, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteParticle(TestSolverId, TestParticle, FVector(0, 0, 10), FVector::ZeroVector);
		Builder.WriteParticleShape(TestSolverId, TestParticle, 1ull);
		Builder.AddFrame(TestSolverId, 2, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.AddFrame(TestSolverId, 3, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteParticle(TestSolverId, TestParticle, FVector(0, 0, 20), FVector::ZeroVector);
		return Builder.Build();
	}

	TArray<Series::FSourceFrame> WalkAll(FChaosVDRecording& Recording, const Series::FWalkRequest& Request, TArray<Series::FUndecodedEntry>& OutUndecoded)
	{
		TArray<Series::FSourceFrame> Frames;
		Series::WalkFrames(Recording, Request, [&Frames](const Series::FSourceFrame& Frame) { Frames.Add(Frame); }, OutUndecoded);
		return Frames;
	}

	double NumberAt(const Series::FSourceFrame& Frame, const FString& Source, const FString& RelativePath)
	{
		const TSharedRef<FJsonObject>* Object = Frame.Sources.Find(Source);
		const TSharedPtr<FJsonValue> Value = Object ? Series::FindPathValue(*Object, RelativePath) : nullptr;
		return Value.IsValid() ? Value->AsNumber() : -1.0e9;
	}

	bool BoolAt(const Series::FSourceFrame& Frame, const FString& Source, const FString& RelativePath)
	{
		const TSharedRef<FJsonObject>* Object = Frame.Sources.Find(Source);
		const TSharedPtr<FJsonValue> Value = Object ? Series::FindPathValue(*Object, RelativePath) : nullptr;
		return Value.IsValid() && Value->Type == EJson::Boolean && Value->AsBool();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesSourcesProbeTypesTest,
	"ChaosVDToolset.Series.Sources.ProbeTypes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesSourcesProbeTypesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	FChaosVDProbeValues Probe;
	Probe.Add(TEXT("bOnGround"), true);
	Probe.Add(TEXT("Count"), 3);
	Probe.Add(TEXT("Speed"), 2.5);
	Probe.Add(TEXT("Facing"), FQuat(FVector::UpVector, UE_HALF_PI));

	FTestRecordingBuilder Builder;
	Builder.AddSolver(TestSolverId, /* bIsServer = */ true);
	Builder.AddFrame(TestSolverId, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteExtraData(TestSolverId, TestParticle, TEXT("Types"), Probe);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	Series::FWalkRequest Request;
	Request.SolverId = TestSolverId;
	Request.ParticleIndex = TestParticle;

	TArray<Series::FUndecodedEntry> Undecoded;
	const TArray<Series::FSourceFrame> Frames = WalkAll(*Recording, Request, Undecoded);
	if (!TestEqual(TEXT("One visit"), Frames.Num(), 1))
	{
		return false;
	}

	const FString Source = TEXT("ExtraData.Types.ChaosVDProbeValues");
	TestTrue(TEXT("A bool lands in Bools as a JSON bool"), BoolAt(Frames[0], Source, TEXT("Bools.bOnGround")));
	TestEqual(TEXT("An integer lands in Ints"), NumberAt(Frames[0], Source, TEXT("Ints.Count")), 3.0);
	TestEqual(TEXT("A floating point number lands in Scalars"), NumberAt(Frames[0], Source, TEXT("Scalars.Speed")), 2.5);
	TestEqual(TEXT("A quaternion lands in Quats"), NumberAt(Frames[0], Source, TEXT("Quats.Facing.W")), FMath::Cos(UE_HALF_PI / 2.0), 1.0e-6);
	TestEqual(TEXT("Booleans no longer go to Scalars"), NumberAt(Frames[0], Source, TEXT("Scalars.bOnGround")), -1.0e9);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesSourcesCarryForwardTest,
	"ChaosVDToolset.Series.Sources.CarryForward",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesSourcesCarryForwardTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeCarryForwardRecording();
	Series::FWalkRequest Request;
	Request.SolverId = TestSolverId;
	Request.ParticleIndex = TestParticle;

	TArray<Series::FUndecodedEntry> Undecoded;
	const TArray<Series::FSourceFrame> Frames = WalkAll(*Recording, Request, Undecoded);

	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 4))
	{
		return false;
	}

	TestFalse(TEXT("No particle state before its first write"), Frames[0].Sources.Contains(TEXT("Particle")));
	TestEqual(TEXT("Frame 1 position"), NumberAt(Frames[1], TEXT("Particle"), TEXT("Pos.Z")), 10.0);
	TestEqual(TEXT("Frame 2 carries frame 1 forward"), NumberAt(Frames[2], TEXT("Particle"), TEXT("Pos.Z")), 10.0);
	TestFalse(TEXT("Frame 2 did not write the particle"), Frames[2].WrittenThisFrame.Contains(TEXT("Particle")));
	TestTrue(TEXT("Frame 3 wrote the particle"), Frames[3].WrittenThisFrame.Contains(TEXT("Particle")));
	TestEqual(TEXT("Frame 3 position"), NumberAt(Frames[3], TEXT("Particle"), TEXT("Pos.Z")), 20.0);
	TestEqual(TEXT("The raw wrapper is reachable"), NumberAt(Frames[3], TEXT("Particle"), TEXT("Raw.ParticlePositionRotation.MX.Z")), 20.0);
	TestEqual(TEXT("Frame facts are a source"), NumberAt(Frames[2], TEXT("Frame"), TEXT("SolverFrame")), 2.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesSourcesStagesAndShapesTest,
	"ChaosVDToolset.Series.Sources.StagesAndShapes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesSourcesStagesAndShapesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeCarryForwardRecording();
	Series::FWalkRequest Request;
	Request.SolverId = TestSolverId;
	Request.ParticleIndex = TestParticle;

	TArray<Series::FUndecodedEntry> Undecoded;
	const TArray<Series::FSourceFrame> Frames = WalkAll(*Recording, Request, Undecoded);
	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 4))
	{
		return false;
	}

	const TSharedRef<FJsonObject>* FrameSource = Frames[1].Sources.Find(TEXT("Frame"));
	const TSharedPtr<FJsonValue> StageName = FrameSource ? Series::FindPathValue(*FrameSource, TEXT("Stages[0].Name")) : nullptr;
	TestTrue(TEXT("Frame 1 lists its stage"), StageName.IsValid() && StageName->AsString() == TEXT("Evolution End"));
	TestEqual(TEXT("The stage wrote one particle"), NumberAt(Frames[1], TEXT("Frame"), TEXT("Stages[0].ParticleWrites")), 1.0);

	const TSharedRef<FJsonObject>* ParticleSource = Frames[1].Sources.Find(TEXT("Particle"));
	const TSharedPtr<FJsonValue> Shapes = ParticleSource ? Series::FindPathValue(*ParticleSource, TEXT("Shapes")) : nullptr;
	TestTrue(TEXT("The particle lists its shapes"), Series::GetValueType(Shapes) == Series::EPathValueType::Array);
	TestEqual(TEXT("The particle has the one shape it was written with"), Series::GetValueType(Shapes) == Series::EPathValueType::Array ? Shapes->AsArray().Num() : -1, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesSourcesExtraDataTest,
	"ChaosVDToolset.Series.Sources.ExtraDataDecodes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesSourcesExtraDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	FChaosVDProbeValues Probe;
	Probe.Add(TEXT("bFalling"), true);

	FTestRecordingBuilder Builder;
	Builder.AddSolver(TestSolverId, /* bIsServer = */ true);
	Builder.AddFrame(TestSolverId, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.AddFrame(TestSolverId, 1, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
	Builder.WriteExtraData(TestSolverId, TestParticle, TEXT("BagProbe"), Probe);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	Series::FWalkRequest Request;
	Request.SolverId = TestSolverId;
	Request.ParticleIndex = TestParticle;

	TArray<Series::FUndecodedEntry> Undecoded;
	const TArray<Series::FSourceFrame> Frames = WalkAll(*Recording, Request, Undecoded);
	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 2))
	{
		return false;
	}

	TestTrue(TEXT("The bag decodes with its keys"), BoolAt(Frames[1], TEXT("ExtraData.BagProbe.ChaosVDProbeValues"), TEXT("Bools.bFalling")));
	TestTrue(TEXT("Nothing is undecoded"), Undecoded.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesSourcesUndecodedTest,
	"ChaosVDToolset.Series.Sources.UndecodedEntry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesSourcesUndecodedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	FChaosVDProbeValues Probe;
	Probe.Add(TEXT("Serial"), 7);

	FTestRecordingBuilder Builder;
	Builder.AddSolver(TestSolverId, /* bIsServer = */ true);
	Builder.AddFrame(TestSolverId, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteExtraDataRaw(TestSolverId, TestParticle, TEXT("Gone"), TEXT("/Script/Nowhere.Missing"), { 1, 2, 3 });
	Builder.WriteExtraData(TestSolverId, TestParticle, TEXT("BagProbe"), Probe);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	Series::FWalkRequest Request;
	Request.SolverId = TestSolverId;
	Request.ParticleIndex = TestParticle;

	TArray<Series::FUndecodedEntry> Undecoded;
	const TArray<Series::FSourceFrame> Frames = WalkAll(*Recording, Request, Undecoded);
	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("One undecoded entry"), Undecoded.Num(), 1);
	if (Undecoded.Num() == 1)
	{
		TestEqual(TEXT("The undecoded type path"), Undecoded[0].TypePath, FString(TEXT("/Script/Nowhere.Missing")));
		TestFalse(TEXT("The reason is given"), Undecoded[0].Reason.IsEmpty());
	}
	TestEqual(TEXT("The other category still decodes"), NumberAt(Frames[0], TEXT("ExtraData.BagProbe.ChaosVDProbeValues"), TEXT("Ints.Serial")), 7.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesSourcesServerFrameTest,
	"ChaosVDToolset.Series.Sources.ServerFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesSourcesServerFrameTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	FTestRecordingBuilder Builder;
	Builder.AddSolver(TestSolverId, /* bIsServer = */ false);
	Builder.AddFrame(TestSolverId, 100, 3, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.AddFrame(TestSolverId, 101, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	Series::FWalkRequest Request;
	Request.SolverId = TestSolverId;

	TArray<Series::FUndecodedEntry> Undecoded;
	const TArray<Series::FSourceFrame> Frames = WalkAll(*Recording, Request, Undecoded);
	if (!TestEqual(TEXT("One visit per frame"), Frames.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("A client adds its tick offset"), Frames[0].ServerFrame, 103);
	TestEqual(TEXT("Without a tick offset there is no server frame"), Frames[1].ServerFrame, INDEX_NONE);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
