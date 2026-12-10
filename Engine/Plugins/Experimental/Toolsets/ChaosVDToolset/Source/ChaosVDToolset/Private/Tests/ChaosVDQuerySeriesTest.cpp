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
	/** Frames 0..3; the particle is written at frames 1 (Z 10) and 3 (Z 20). */
	TSharedRef<FChaosVDRecording> MakeQueryRecording()
	{
		FTestRecordingBuilder Builder;
		Builder.AddSolver(1, /* bIsServer = */ true);
		Builder.AddFrame(1, 0, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ true);
		Builder.AddFrame(1, 1, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteParticle(1, 5, FVector(0, 0, 10), FVector::ZeroVector);
		Builder.AddFrame(1, 2, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.AddFrame(1, 3, INDEX_NONE, /* bResim = */ false, /* bKeyFrame = */ false);
		Builder.WriteParticle(1, 5, FVector(0, 0, 20), FVector::ZeroVector);
		return Builder.Build();
	}

	Series::FWalkRequest MakeQueryRequest()
	{
		Series::FWalkRequest Request;
		Request.SolverId = 1;
		Request.ParticleIndex = 5;
		return Request;
	}

	TArray<TSharedPtr<FJsonValue>> RowsOf(const TSharedRef<FJsonObject>& Result)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		return Result->TryGetArrayField(TEXT("Rows"), Rows) ? *Rows : TArray<TSharedPtr<FJsonValue>>();
	}

	int32 RowFrame(const TSharedPtr<FJsonValue>& Row)
	{
		return static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("SolverFrame")));
	}

	/** The Values object of a row, or an empty object when the row has none. */
	TSharedRef<FJsonObject> RowValues(const TSharedPtr<FJsonValue>& Row)
	{
		const TSharedPtr<FJsonObject>* Values = nullptr;
		return Row->AsObject().IsValid() && Row->AsObject()->TryGetObjectField(TEXT("Values"), Values) ? Values->ToSharedRef() : MakeShared<FJsonObject>();
	}

	bool RowIsStale(const TSharedPtr<FJsonValue>& Row, const FString& Path)
	{
		const TArray<TSharedPtr<FJsonValue>>* Stale = nullptr;
		if (!Row->AsObject()->TryGetArrayField(TEXT("Stale"), Stale))
		{
			return false;
		}
		return Stale->ContainsByPredicate([&Path](const TSharedPtr<FJsonValue>& Value) { return Value->AsString() == Path; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDQuerySeriesRowsTest,
	"ChaosVDToolset.Series.Query.Rows",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDQuerySeriesRowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeQueryRecording();
	TArray<TSharedPtr<FJsonValue>> AllRows;
	const TSharedRef<FJsonObject> Result = Series::QuerySeries(*Recording, MakeQueryRequest(), { TEXT("Particle.Pos.Z"), TEXT("Frame.bResim") },
		/* bOnlyChanges = */ false, 0.0, 50, /* bComplete = */ true, AllRows);

	const TArray<TSharedPtr<FJsonValue>> Rows = RowsOf(Result);
	if (!TestEqual(TEXT("Rows start at the first frame with data"), Rows.Num(), 3))
	{
		return false;
	}

	TestEqual(TEXT("First row frame"), RowFrame(Rows[0]), 1);
	TestEqual(TEXT("Frame 1 value"), RowValues(Rows[0])->GetNumberField(TEXT("Particle.Pos.Z")), 10.0);
	TestTrue(TEXT("Frame 2 carries a stale particle value"), RowIsStale(Rows[1], TEXT("Particle.Pos.Z")));
	TestFalse(TEXT("Frame 3 wrote the particle"), RowIsStale(Rows[2], TEXT("Particle.Pos.Z")));
	TestTrue(TEXT("Frame paths are included as context"), RowValues(Rows[1])->HasField(TEXT("Frame.bResim")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDQuerySeriesOnlyChangesTest,
	"ChaosVDToolset.Series.Query.OnlyChanges",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDQuerySeriesOnlyChangesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeQueryRecording();
	TArray<TSharedPtr<FJsonValue>> AllRows;
	const TSharedRef<FJsonObject> Result = Series::QuerySeries(*Recording, MakeQueryRequest(), { TEXT("Particle.Pos.Z"), TEXT("Frame.bResim") },
		/* bOnlyChanges = */ true, 0.0, 50, /* bComplete = */ true, AllRows);

	const TArray<TSharedPtr<FJsonValue>> Rows = RowsOf(Result);
	if (!TestEqual(TEXT("Only the frames where a value changed"), Rows.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("First change"), RowFrame(Rows[0]), 1);
	TestEqual(TEXT("Second change"), RowFrame(Rows[1]), 3);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDQuerySeriesOnlyChangesIgnoresFrameContextTest,
	"ChaosVDToolset.Series.Query.OnlyChangesIgnoresFrameContext",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDQuerySeriesOnlyChangesIgnoresFrameContextTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeQueryRecording();
	TArray<TSharedPtr<FJsonValue>> AllRows;
	const TSharedRef<FJsonObject> WithData = Series::QuerySeries(*Recording, MakeQueryRequest(), { TEXT("Particle.Pos.Z"), TEXT("Frame.InternalFrame") },
		/* bOnlyChanges = */ true, 0.0, 50, /* bComplete = */ true, AllRows);
	TestEqual(TEXT("Frame paths are context: only data changes emit rows"), RowsOf(WithData).Num(), 2);

	const TSharedRef<FJsonObject> FrameOnly = Series::QuerySeries(*Recording, MakeQueryRequest(), { TEXT("Frame.InternalFrame") },
		/* bOnlyChanges = */ true, 0.0, 50, /* bComplete = */ true, AllRows);
	TestEqual(TEXT("With only Frame paths, their changes count"), RowsOf(FrameOnly).Num(), 4);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDQuerySeriesUnknownPathTest,
	"ChaosVDToolset.Series.Query.UnknownPath",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDQuerySeriesUnknownPathTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeQueryRecording();
	TArray<TSharedPtr<FJsonValue>> AllRows;
	const TSharedRef<FJsonObject> Result = Series::QuerySeries(*Recording, MakeQueryRequest(), { TEXT("Particle.Pos.Q"), TEXT("Particle.Pos.Z") },
		/* bOnlyChanges = */ false, 0.0, 50, /* bComplete = */ true, AllRows);

	TestEqual(TEXT("The known path still returns rows"), RowsOf(Result).Num(), 3);

	const TArray<TSharedPtr<FJsonValue>>* Unknown = nullptr;
	if (!TestTrue(TEXT("UnknownPaths is reported"), Result->TryGetArrayField(TEXT("UnknownPaths"), Unknown) && Unknown->Num() == 1))
	{
		return false;
	}

	const TSharedPtr<FJsonObject> Entry = (*Unknown)[0]->AsObject();
	TestEqual(TEXT("The unknown path"), Entry->GetStringField(TEXT("Path")), FString(TEXT("Particle.Pos.Q")));
	const TArray<TSharedPtr<FJsonValue>>* Suggestions = nullptr;
	TestTrue(TEXT("Suggestions are given"), Entry->TryGetArrayField(TEXT("Suggestions"), Suggestions));
	if (Suggestions)
	{
		TestTrue(TEXT("At most five suggestions"), Suggestions->Num() <= 5);
		TestTrue(TEXT("The closest path is suggested"), Suggestions->ContainsByPredicate([](const TSharedPtr<FJsonValue>& Value) { return Value->AsString() == TEXT("Particle.Pos.Z"); }));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDQuerySeriesMaxRowsTest,
	"ChaosVDToolset.Series.Query.MaxRows",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDQuerySeriesMaxRowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FChaosVDRecording> Recording = MakeQueryRecording();
	TArray<TSharedPtr<FJsonValue>> AllRows;
	const TSharedRef<FJsonObject> Result = Series::QuerySeries(*Recording, MakeQueryRequest(), { TEXT("Particle.Pos.Z") },
		/* bOnlyChanges = */ false, 0.0, 1, /* bComplete = */ true, AllRows);

	TestEqual(TEXT("One row inline"), RowsOf(Result).Num(), 1);
	TestEqual(TEXT("RowCount counts every row"), static_cast<int32>(Result->GetNumberField(TEXT("RowCount"))), 3);
	TestEqual(TEXT("Every row is kept for the dump"), AllRows.Num(), 3);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
