// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Series/ChaosVDSeriesQueries.h"
#include "Tests/ChaosVDTestRecordingBuilder.h"

namespace UE::ChaosVDToolset::Tests
{
	constexpr int32 CompareServerSolver = 1;
	constexpr int32 CompareClientSolver = 2;
	constexpr int32 CompareParticle = 5;

	/** Server internal frames 10..12 with Pos.Z 0, 1, 2. */
	TSharedRef<FChaosVDRecording> MakeServerRecording()
	{
		FTestRecordingBuilder Builder;
		Builder.AddSolver(CompareServerSolver, /* bIsServer = */ true);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Builder.AddFrame(CompareServerSolver, 10 + Index, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ Index == 0);
			Builder.WriteParticle(CompareServerSolver, CompareParticle, FVector(0, 0, Index), FVector::ZeroVector);
		}
		return Builder.Build();
	}

	/** Client internal frames 7..9 with tick offset 3 (server frames 10..12) and Pos.Z 0, 1, 2.5, plus optional extra frames. */
	TSharedRef<FChaosVDRecording> MakeClientRecording(bool bAddResimFrame, bool bAddUnalignedFrame)
	{
		FTestRecordingBuilder Builder;
		Builder.AddSolver(CompareClientSolver, /* bIsServer = */ false);
		const double ClientZ[] = { 0.0, 1.0, 2.5 };
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Builder.AddFrame(CompareClientSolver, 7 + Index, 3, /* bResim = */ false, /* bKeyFrame = */ Index == 0);
			Builder.WriteParticle(CompareClientSolver, CompareParticle, FVector(0, 0, ClientZ[Index]), FVector::ZeroVector);
		}
		if (bAddResimFrame)
		{
			Builder.AddFrame(CompareClientSolver, 8, 3, /* bResim = */ true, /* bKeyFrame = */ false);
			Builder.WriteParticle(CompareClientSolver, CompareParticle, FVector(0, 0, 9), FVector::ZeroVector);
		}
		if (bAddUnalignedFrame)
		{
			Builder.AddFrame(CompareClientSolver, 10, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
			Builder.WriteParticle(CompareClientSolver, CompareParticle, FVector(0, 0, 4), FVector::ZeroVector);
		}
		return Builder.Build();
	}

	TSharedRef<FJsonObject> RunCompare(FChaosVDRecording& Server, FChaosVDRecording& Client)
	{
		Series::FWalkRequest ServerRequest;
		ServerRequest.SolverId = CompareServerSolver;
		ServerRequest.ParticleIndex = CompareParticle;

		Series::FWalkRequest ClientRequest;
		ClientRequest.SolverId = CompareClientSolver;
		ClientRequest.ParticleIndex = CompareParticle;

		TArray<TSharedPtr<FJsonValue>> AllRows;
		return Series::CompareSeries(Server, ServerRequest, Client, ClientRequest, { TEXT("Particle.Pos.Z") }, 0.1, 50, /* bComplete = */ true, AllRows);
	}

	TSharedRef<FJsonObject> RunCompareWith(FChaosVDRecording& Server, FChaosVDRecording& Client, const TArray<FString>& Paths, const FString& Stage)
	{
		Series::FWalkRequest ServerRequest;
		ServerRequest.SolverId = CompareServerSolver;
		ServerRequest.ParticleIndex = CompareParticle;
		ServerRequest.Stage = Stage;

		Series::FWalkRequest ClientRequest;
		ClientRequest.SolverId = CompareClientSolver;
		ClientRequest.ParticleIndex = CompareParticle;
		ClientRequest.Stage = Stage;

		TArray<TSharedPtr<FJsonValue>> AllRows;
		return Series::CompareSeries(Server, ServerRequest, Client, ClientRequest, Paths, 0.1, 50, /* bComplete = */ true, AllRows);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCompareSeriesAlignsTest,
	"ChaosVDToolset.Series.Compare.AlignsByServerFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCompareSeriesAlignsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Server = MakeServerRecording();
	const TSharedRef<FChaosVDRecording> Client = MakeClientRecording(/* bAddResimFrame = */ false, /* bAddUnalignedFrame = */ false);
	const TSharedRef<FJsonObject> Result = RunCompare(*Server, *Client);

	TestEqual(TEXT("Three server frames align"), static_cast<int32>(Result->GetNumberField(TEXT("AlignedFrameCount"))), 3);
	TestEqual(TEXT("One frame differs beyond tolerance"), static_cast<int32>(Result->GetNumberField(TEXT("FramesOverTolerance"))), 1);

	const TSharedPtr<FJsonObject>* MaxDiff = nullptr;
	if (TestTrue(TEXT("MaxDiff is reported"), Result->TryGetObjectField(TEXT("MaxDiff"), MaxDiff)))
	{
		const TSharedPtr<FJsonObject>* PosZ = nullptr;
		if (TestTrue(TEXT("The path has a MaxDiff"), (*MaxDiff)->TryGetObjectField(TEXT("Particle.Pos.Z"), PosZ)))
		{
			TestEqual(TEXT("The largest difference is at server frame 12"), static_cast<int32>((*PosZ)->GetNumberField(TEXT("ServerFrame"))), 12);
			TestEqual(TEXT("The largest difference value"), (*PosZ)->GetNumberField(TEXT("Value")), 0.5);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCompareSeriesResimIgnoredTest,
	"ChaosVDToolset.Series.Compare.ResimIgnored",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCompareSeriesResimIgnoredTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Server = MakeServerRecording();
	const TSharedRef<FChaosVDRecording> Client = MakeClientRecording(/* bAddResimFrame = */ true, /* bAddUnalignedFrame = */ false);
	const TSharedRef<FJsonObject> Result = RunCompare(*Server, *Client);

	TestEqual(TEXT("The resimulated sample does not add a difference"), static_cast<int32>(Result->GetNumberField(TEXT("FramesOverTolerance"))), 1);

	const TArray<TSharedPtr<FJsonValue>>* ResimFrames = nullptr;
	TestTrue(TEXT("Resimulated server frames are listed"), Result->TryGetArrayField(TEXT("ResimServerFramesB"), ResimFrames) && ResimFrames->Num() == 1 && static_cast<int32>((*ResimFrames)[0]->AsNumber()) == 11);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCompareSeriesUnalignedTest,
	"ChaosVDToolset.Series.Compare.Unaligned",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCompareSeriesUnalignedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Server = MakeServerRecording();
	const TSharedRef<FChaosVDRecording> Client = MakeClientRecording(/* bAddResimFrame = */ false, /* bAddUnalignedFrame = */ true);
	const TSharedRef<FJsonObject> Result = RunCompare(*Server, *Client);

	TestEqual(TEXT("The unaligned frame is not paired"), static_cast<int32>(Result->GetNumberField(TEXT("AlignedFrameCount"))), 3);
	const TSharedPtr<FJsonObject>* Unaligned = nullptr;
	if (TestTrue(TEXT("UnalignedFrames is reported"), Result->TryGetObjectField(TEXT("UnalignedFrames"), Unaligned)))
	{
		TestEqual(TEXT("One unaligned client frame"), static_cast<int32>((*Unaligned)->GetNumberField(TEXT("B"))), 1);
		TestEqual(TEXT("No unaligned server frame"), static_cast<int32>((*Unaligned)->GetNumberField(TEXT("A"))), 0);
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCompareSeriesFramePathsAreContextTest,
	"ChaosVDToolset.Series.Compare.FramePathsAreContext",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCompareSeriesFramePathsAreContextTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Server = MakeServerRecording();
	const TSharedRef<FChaosVDRecording> Client = MakeClientRecording(/* bAddResimFrame = */ false, /* bAddUnalignedFrame = */ false);
	const TSharedRef<FJsonObject> Result = RunCompareWith(*Server, *Client, { TEXT("Particle.Pos.Z"), TEXT("Frame.InternalFrame") }, TEXT(""));

	TestFalse(TEXT("The compare succeeds"), Result->HasField(TEXT("Error")));
	TestEqual(TEXT("Internal frames differ on every frame, but only the data path counts"), static_cast<int32>(Result->GetNumberField(TEXT("FramesOverTolerance"))), 1);

	const TSharedPtr<FJsonObject>* MaxDiff = nullptr;
	if (TestTrue(TEXT("MaxDiff is reported"), Result->TryGetObjectField(TEXT("MaxDiff"), MaxDiff)))
	{
		TestFalse(TEXT("Frame paths have no MaxDiff"), (*MaxDiff)->HasField(TEXT("Frame.InternalFrame")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCompareSeriesStageNotFoundTest,
	"ChaosVDToolset.Series.Compare.StageNotFound",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCompareSeriesStageNotFoundTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Server = MakeServerRecording();
	const TSharedRef<FChaosVDRecording> Client = MakeClientRecording(/* bAddResimFrame = */ false, /* bAddUnalignedFrame = */ false);

	const TSharedRef<FJsonObject> Missing = RunCompareWith(*Server, *Client, { TEXT("Particle.Pos.Z") }, TEXT("No Such Stage"));
	TestTrue(TEXT("A stage that no frame has is an error"), Missing->GetStringField(TEXT("Error")).Contains(TEXT("No Such Stage")));

	const TSharedRef<FJsonObject> Found = RunCompareWith(*Server, *Client, { TEXT("Particle.Pos.Z") }, TEXT("Evolution End"));
	TestFalse(TEXT("A stage the frames have compares"), Found->HasField(TEXT("Error")));
	TestEqual(TEXT("Every frame aligns at that stage"), static_cast<int32>(Found->GetNumberField(TEXT("AlignedFrameCount"))), 3);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCompareSeriesFramePathsOnlyTest,
	"ChaosVDToolset.Series.Compare.FramePathsOnly",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCompareSeriesFramePathsOnlyTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Server = MakeServerRecording();
	const TSharedRef<FChaosVDRecording> Client = MakeClientRecording(/* bAddResimFrame = */ false, /* bAddUnalignedFrame = */ false);
	const TSharedRef<FJsonObject> Result = RunCompareWith(*Server, *Client, { TEXT("Frame.InternalFrame") }, TEXT(""));

	TestTrue(TEXT("Comparing only frame paths is an error that asks for a data path"), Result->GetStringField(TEXT("Error")).Contains(TEXT("data path")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
