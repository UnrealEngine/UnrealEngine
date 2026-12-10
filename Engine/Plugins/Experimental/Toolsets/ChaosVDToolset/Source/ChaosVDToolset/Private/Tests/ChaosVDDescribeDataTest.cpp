// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataWrappers/ChaosVDParticleDataWrapper.h"
#include "DataWrappers/ChaosVDProbeValues.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Series/ChaosVDSeriesQueries.h"
#include "Tests/ChaosVDTestRecordingBuilder.h"

namespace UE::ChaosVDToolset::Tests
{
	/** Frames 0..3; the particle is written at frames 1 (Z 10) and 3 (Z 20); a bag probe at frame 2. */
	TSharedRef<FChaosVDRecording> MakeDescribeRecording()
	{
		FChaosVDProbeValues Probe;
		Probe.Add(TEXT("bFalling"), true);

		FTestRecordingBuilder Builder;
		Builder.AddSolver(1, /* bIsServer = */ true);
		Builder.AddFrame(1, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
		Builder.AddFrame(1, 1, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteParticle(1, 5, FVector(0, 0, 10), FVector::ZeroVector);
		Builder.AddFrame(1, 2, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteExtraData(1, 5, TEXT("BagProbe"), Probe);
		Builder.AddFrame(1, 3, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteParticle(1, 5, FVector(0, 0, 20), FVector::ZeroVector);
		return Builder.Build();
	}

	Series::FWalkRequest MakeParticleRequest()
	{
		Series::FWalkRequest Request;
		Request.SolverId = 1;
		Request.ParticleIndex = 5;
		return Request;
	}

	TSharedPtr<FJsonObject> FindPathEntry(const TSharedRef<FJsonObject>& Result, const FString& Path)
	{
		const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
		if (!Result->TryGetArrayField(TEXT("Paths"), Paths))
		{
			return nullptr;
		}
		for (const TSharedPtr<FJsonValue>& Entry : *Paths)
		{
			const TSharedPtr<FJsonObject> Object = Entry->AsObject();
			if (Object.IsValid() && Object->GetStringField(TEXT("Path")) == Path)
			{
				return Object;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDescribeDataListsPathsTest,
	"ChaosVDToolset.Series.Describe.ListsPaths",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDDescribeDataListsPathsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeDescribeRecording();
	const TSharedRef<FJsonObject> Result = Series::DescribeData(*Recording, MakeParticleRequest(), /* bComplete = */ true, INDEX_NONE, TEXT(""));

	const TSharedPtr<FJsonObject> PosZ = FindPathEntry(Result, TEXT("Particle.Pos.Z"));
	TestTrue(TEXT("Particle.Pos.Z is listed"), PosZ.IsValid());
	if (PosZ.IsValid())
	{
		TestEqual(TEXT("Particle.Pos.Z is a number"), PosZ->GetStringField(TEXT("Type")), FString(TEXT("number")));
		TestEqual(TEXT("Particle.Pos.Z is known on frames 1 to 3"), static_cast<int32>(PosZ->GetNumberField(TEXT("FramesPresent"))), 3);
	}

	TestTrue(TEXT("The bag probe path is listed"), FindPathEntry(Result, TEXT("ExtraData.BagProbe.ChaosVDProbeValues.Bools.bFalling")).IsValid());
	TestFalse(TEXT("ValuesAtFrame is absent unless requested"), Result->HasField(TEXT("ValuesAtFrame")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDescribeDataCollapsesArraysTest,
	"ChaosVDToolset.Series.Describe.CollapsesArrays",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDDescribeDataCollapsesArraysTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	FChaosVDParticleDataWrapper WithShapes;
	WithShapes.CollisionDataPerShape.SetNum(3);

	FTestRecordingBuilder Builder;
	Builder.AddSolver(1, /* bIsServer = */ true);
	Builder.AddFrame(1, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
	Builder.WriteExtraData(1, 5, TEXT("ArrayProbe"), WithShapes);
	const TSharedRef<FChaosVDRecording> Recording = Builder.Build();

	const TSharedRef<FJsonObject> Result = Series::DescribeData(*Recording, MakeParticleRequest(), /* bComplete = */ true, INDEX_NONE, TEXT(""));

	const FString Prefix = TEXT("ExtraData.ArrayProbe.ChaosVDParticleDataWrapper.CollisionDataPerShape");
	TestTrue(TEXT("Array elements are described once"), FindPathEntry(Result, Prefix + TEXT("[*].bSimCollision")).IsValid());
	TestFalse(TEXT("Element indices are not listed one by one"), FindPathEntry(Result, Prefix + TEXT("[1].bSimCollision")).IsValid());

	const TSharedPtr<FJsonObject> ArrayEntry = FindPathEntry(Result, Prefix);
	TestTrue(TEXT("The array itself is listed"), ArrayEntry.IsValid());
	if (ArrayEntry.IsValid())
	{
		TestEqual(TEXT("The largest array size is reported"), static_cast<int32>(ArrayEntry->GetNumberField(TEXT("MaxElements"))), 3);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDescribeDataIncompleteTest,
	"ChaosVDToolset.Series.Describe.Incomplete",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDDescribeDataIncompleteTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeDescribeRecording();
	const TSharedRef<FJsonObject> Result = Series::DescribeData(*Recording, MakeParticleRequest(), /* bComplete = */ false, INDEX_NONE, TEXT(""));

	bool bComplete = true;
	TestTrue(TEXT("bComplete is reported"), Result->TryGetBoolField(TEXT("bComplete"), bComplete));
	TestFalse(TEXT("An incomplete analysis is reported as incomplete"), bComplete);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDescribeDataValuesAtFrameTest,
	"ChaosVDToolset.Series.Describe.ValuesAtFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDDescribeDataValuesAtFrameTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeDescribeRecording();
	const TSharedRef<FJsonObject> Result = Series::DescribeData(*Recording, MakeParticleRequest(), /* bComplete = */ true, 2, TEXT(""));

	const TSharedPtr<FJsonObject>* Values = nullptr;
	TestTrue(TEXT("ValuesAtFrame is present"), Result->TryGetObjectField(TEXT("ValuesAtFrame"), Values));
	if (Values && Values->IsValid())
	{
		double PosZ = 0.0;
		TestTrue(TEXT("Particle.Pos.Z has a value"), (*Values)->TryGetNumberField(TEXT("Particle.Pos.Z"), PosZ));
		TestEqual(TEXT("Frame 2 carries frame 1's position"), PosZ, 10.0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
