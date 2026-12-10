// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MassCharacterFragments.h"
#include "Misc/AutomationTest.h"

namespace UE::MassCharacters::Tests::BufferedInterp
{

static FReplicatedTransformSnapshot MakeSnapshot(const double ReceiveTime, const double LocationX, const float Yaw = 0.f
	, const double VelocityX = 0.0)
{
	FReplicatedTransformSnapshot Snapshot;
	Snapshot.ReceiveTime = ReceiveTime;
	Snapshot.Location = FVector(LocationX, 0.0, 0.0);
	Snapshot.Yaw = Yaw;
	Snapshot.Velocity = FVector(VelocityX, 0.0, 0.0);
	return Snapshot;
}

/** Pushes snapshots at ReceiveTime 0..Count-1, each with LocationX equal to its time. */
static void FillBuffer(FMassCharacterBufferedInterpTransformFragment& Fragment, const int32 Count)
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Fragment.PushSnapshot(MakeSnapshot(Index, Index));
	}
}

static FVector AlongX(const double X)
{
	return FVector(X, 0.0, 0.0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferedInterpPushKeepsNewestInOrderTest,
	"System.Mass.Characters.BufferedInterp.PushKeepsNewestInOrder",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FBufferedInterpPushKeepsNewestInOrderTest::RunTest(const FString& Parameters)
{
	constexpr int32 MaxSnapshots = FMassCharacterBufferedInterpTransformFragment::MaxSnapshots;

	{
		FMassCharacterBufferedInterpTransformFragment Fragment;
		const int32 PartialCount = 3;
		FillBuffer(Fragment, PartialCount);

		TestEqual(TEXT("Partial buffer counts every push"), Fragment.SnapshotCount, PartialCount);
		TestEqual(TEXT("Oldest is the first push"), Fragment.GetSnapshot(0).ReceiveTime, 0.0);
		TestEqual(TEXT("Newest is the last push"), Fragment.GetSnapshot(PartialCount - 1).ReceiveTime, static_cast<double>(PartialCount - 1));
	}

	{
		FMassCharacterBufferedInterpTransformFragment Fragment;
		const int32 Overflow = 2;
		FillBuffer(Fragment, MaxSnapshots + Overflow);

		TestEqual(TEXT("Count is capped at MaxSnapshots"), Fragment.SnapshotCount, MaxSnapshots);
		TestEqual(TEXT("Oldest is the first snapshot that survived the wrap"), Fragment.GetSnapshot(0).ReceiveTime, static_cast<double>(Overflow));
		TestEqual(TEXT("Newest is the last push"), Fragment.GetSnapshot(MaxSnapshots - 1).ReceiveTime, static_cast<double>(MaxSnapshots + Overflow - 1));

		bool bInOrder = true;
		for (int32 Index = 1; Index < MaxSnapshots; ++Index)
		{
			bInOrder &= Fragment.GetSnapshot(Index).ReceiveTime > Fragment.GetSnapshot(Index - 1).ReceiveTime;
		}
		TestTrue(TEXT("Logical order stays oldest to newest after wrapping"), bInOrder);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferedInterpPushOverwritesNewestWhileOldestIsNeededTest,
	"System.Mass.Characters.BufferedInterp.PushOverwritesNewestWhileOldestIsNeeded",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FBufferedInterpPushOverwritesNewestWhileOldestIsNeededTest::RunTest(const FString& Parameters)
{
	constexpr int32 MaxSnapshots = FMassCharacterBufferedInterpTransformFragment::MaxSnapshots;
	const double IncomingTime = MaxSnapshots;
	// FillBuffer puts the oldest pair at times 0 and 1.
	const double SecondOldestTime = 1.0;

	{
		FMassCharacterBufferedInterpTransformFragment Fragment;
		FillBuffer(Fragment, MaxSnapshots - 1);
		const double RenderTimeBeforeOldest = -1.0;
		Fragment.PushSnapshot(MakeSnapshot(IncomingTime, IncomingTime), RenderTimeBeforeOldest);

		TestEqual(TEXT("A buffer with room appends"), Fragment.SnapshotCount, MaxSnapshots);
		TestEqual(TEXT("Appending keeps the oldest"), Fragment.GetSnapshot(0).ReceiveTime, 0.0);
		TestEqual(TEXT("Appending adds the newest"), Fragment.GetSnapshot(MaxSnapshots - 1).ReceiveTime, IncomingTime);
	}

	{
		FMassCharacterBufferedInterpTransformFragment Fragment;
		FillBuffer(Fragment, MaxSnapshots);
		const int32 WriteIndexBefore = Fragment.WriteIndex;
		const double RenderTimeBracketedByOldestPair = 0.5;
		Fragment.PushSnapshot(MakeSnapshot(IncomingTime, IncomingTime), RenderTimeBracketedByOldestPair);

		TestEqual(TEXT("A full buffer that still needs its oldest keeps the count"), Fragment.SnapshotCount, MaxSnapshots);
		TestEqual(TEXT("The oldest snapshot is kept"), Fragment.GetSnapshot(0).ReceiveTime, 0.0);
		TestEqual(TEXT("The newest slot takes the incoming snapshot"), Fragment.GetSnapshot(MaxSnapshots - 1).ReceiveTime, IncomingTime);
		TestEqual(TEXT("The write position does not advance"), Fragment.WriteIndex, WriteIndexBefore);
	}

	{
		FMassCharacterBufferedInterpTransformFragment Fragment;
		FillBuffer(Fragment, MaxSnapshots);
		Fragment.PushSnapshot(MakeSnapshot(IncomingTime, IncomingTime), SecondOldestTime);

		TestEqual(TEXT("At the second oldest snapshot's time the count stays capped"), Fragment.SnapshotCount, MaxSnapshots);
		TestEqual(TEXT("At the second oldest snapshot's time the oldest is dropped"), Fragment.GetSnapshot(0).ReceiveTime, SecondOldestTime);
		TestEqual(TEXT("At the second oldest snapshot's time the incoming snapshot is the newest")
			, Fragment.GetSnapshot(MaxSnapshots - 1).ReceiveTime, IncomingTime);
	}

	{
		FMassCharacterBufferedInterpTransformFragment Fragment;
		FillBuffer(Fragment, MaxSnapshots);
		const double RenderTimePastOldestPair = 1.5;
		Fragment.PushSnapshot(MakeSnapshot(IncomingTime, IncomingTime), RenderTimePastOldestPair);

		TestEqual(TEXT("A full buffer whose oldest is outside the render bracket still caps the count"), Fragment.SnapshotCount, MaxSnapshots);
		TestEqual(TEXT("The oldest snapshot is dropped"), Fragment.GetSnapshot(0).ReceiveTime, SecondOldestTime);
		TestEqual(TEXT("The incoming snapshot is the newest"), Fragment.GetSnapshot(MaxSnapshots - 1).ReceiveTime, IncomingTime);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferedInterpFlushResetsBufferStateTest,
	"System.Mass.Characters.BufferedInterp.FlushResetsBufferState",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FBufferedInterpFlushResetsBufferStateTest::RunTest(const FString& Parameters)
{
	const int32 Overflow = 3;
	const double SampleTime = 0.0;
	const double PostFlushTime = 10.0;

	FMassCharacterBufferedInterpTransformFragment Fragment;
	FillBuffer(Fragment, FMassCharacterBufferedInterpTransformFragment::MaxSnapshots + Overflow);
	Fragment.bIsExtrapolating = true;

	Fragment.FlushBuffer();

	TestEqual(TEXT("Flush empties the buffer"), Fragment.SnapshotCount, 0);
	TestEqual(TEXT("Flush rewinds the write position"), Fragment.WriteIndex, 0);
	TestFalse(TEXT("Flush clears the extrapolating flag"), Fragment.bIsExtrapolating);

	FVector Location;
	float Yaw = 0.f;
	FVector Velocity;
	TestFalse(TEXT("A flushed buffer has nothing to sample"), Fragment.SampleAtTime(SampleTime, Location, Yaw, Velocity));

	Fragment.PushSnapshot(MakeSnapshot(PostFlushTime, PostFlushTime));
	TestEqual(TEXT("The buffer accepts pushes after a flush"), Fragment.SnapshotCount, 1);
	TestEqual(TEXT("The first push after a flush is the oldest"), Fragment.GetSnapshot(0).ReceiveTime, PostFlushTime);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferedInterpSampleAtTimeTest,
	"System.Mass.Characters.BufferedInterp.SampleAtTime",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FBufferedInterpSampleAtTimeTest::RunTest(const FString& Parameters)
{
	const double FirstTime = 1.0;
	const double SecondTime = 2.0;
	const double ThirdTime = 3.0;
	const double FirstX = 100.0;
	const double SecondX = 200.0;
	const double ThirdX = 400.0;
	const float FirstYaw = 0.f;
	const float LaterYaw = 90.f;
	const double FirstVelocityX = 10.0;
	const double SecondVelocityX = 30.0;
	const double ThirdVelocityX = 50.0;

	const double BeforeOldestTime = 0.5;
	const double InsideFirstPairTime = 1.5;
	const double InsideSecondPairTime = 2.5;
	const double PastNewestTime = 10.0;

	FVector Location;
	float Yaw = 0.f;
	FVector Velocity;

	{
		const FMassCharacterBufferedInterpTransformFragment Empty;
		TestFalse(TEXT("An empty buffer returns false"), Empty.SampleAtTime(FirstTime, Location, Yaw, Velocity));
	}

	FMassCharacterBufferedInterpTransformFragment Fragment;
	Fragment.PushSnapshot(MakeSnapshot(FirstTime, FirstX, FirstYaw, FirstVelocityX));
	Fragment.PushSnapshot(MakeSnapshot(SecondTime, SecondX, LaterYaw, SecondVelocityX));
	Fragment.PushSnapshot(MakeSnapshot(ThirdTime, ThirdX, LaterYaw, ThirdVelocityX));

	TestTrue(TEXT("Sampling before the oldest snapshot succeeds"), Fragment.SampleAtTime(BeforeOldestTime, Location, Yaw, Velocity));
	TestEqual(TEXT("Before the oldest, the location holds at the oldest snapshot"), Location, AlongX(FirstX));
	TestEqual(TEXT("Before the oldest, velocity is zero"), Velocity, FVector::ZeroVector);

	TestTrue(TEXT("Sampling inside the first pair succeeds"), Fragment.SampleAtTime(InsideFirstPairTime, Location, Yaw, Velocity));
	TestEqual(TEXT("Location interpolates inside the first pair"), Location, AlongX((FirstX + SecondX) * 0.5));
	TestNearlyEqual(TEXT("Yaw interpolates inside the first pair"), Yaw, (FirstYaw + LaterYaw) * 0.5f);
	TestEqual(TEXT("Velocity interpolates inside the first pair"), Velocity, AlongX((FirstVelocityX + SecondVelocityX) * 0.5));

	TestTrue(TEXT("Sampling inside the second pair succeeds"), Fragment.SampleAtTime(InsideSecondPairTime, Location, Yaw, Velocity));
	TestEqual(TEXT("Location interpolates inside the second pair"), Location, AlongX((SecondX + ThirdX) * 0.5));
	TestEqual(TEXT("Velocity interpolates inside the second pair"), Velocity, AlongX((SecondVelocityX + ThirdVelocityX) * 0.5));

	TestTrue(TEXT("Sampling past the newest snapshot succeeds"), Fragment.SampleAtTime(PastNewestTime, Location, Yaw, Velocity));
	TestEqual(TEXT("Past the newest, the location holds at the newest snapshot"), Location, AlongX(ThirdX));
	TestEqual(TEXT("Past the newest, the newest velocity is returned"), Velocity, AlongX(ThirdVelocityX));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferedInterpSampleTakesShortestYawPathTest,
	"System.Mass.Characters.BufferedInterp.SampleTakesShortestYawPath",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FBufferedInterpSampleTakesShortestYawPathTest::RunTest(const FString& Parameters)
{
	const double FirstTime = 1.0;
	const double SecondTime = 2.0;
	const double MidpointTime = 1.5;
	const double LocationX = 0.0;
	const float YawBeforeWrap = 350.f;
	const float YawAfterWrap = 10.f;
	const float WrapYaw = 0.f;

	FMassCharacterBufferedInterpTransformFragment Fragment;
	Fragment.PushSnapshot(MakeSnapshot(FirstTime, LocationX, YawBeforeWrap));
	Fragment.PushSnapshot(MakeSnapshot(SecondTime, LocationX, YawAfterWrap));

	FVector Location;
	float Yaw = 0.f;
	FVector Velocity;
	TestTrue(TEXT("Sampling between the snapshots succeeds"), Fragment.SampleAtTime(MidpointTime, Location, Yaw, Velocity));
	TestNearlyEqual(TEXT("Yaw crosses the wrap through the short arc"), FMath::FindDeltaAngleDegrees(Yaw, WrapYaw), 0.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBufferedInterpSampleHandlesCoincidentSnapshotsTest,
	"System.Mass.Characters.BufferedInterp.SampleHandlesCoincidentSnapshots",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FBufferedInterpSampleHandlesCoincidentSnapshotsTest::RunTest(const FString& Parameters)
{
	const double FirstTime = 1.0;
	const double CoincidentTime = 2.0;
	const double FirstX = 100.0;
	const double EarlierCoincidentX = 200.0;
	const double LaterCoincidentX = 300.0;

	FMassCharacterBufferedInterpTransformFragment Fragment;
	Fragment.PushSnapshot(MakeSnapshot(FirstTime, FirstX));
	Fragment.PushSnapshot(MakeSnapshot(CoincidentTime, EarlierCoincidentX));
	Fragment.PushSnapshot(MakeSnapshot(CoincidentTime, LaterCoincidentX));

	FVector Location;
	float Yaw = 0.f;
	FVector Velocity;
	TestTrue(TEXT("Sampling at a coincident time succeeds"), Fragment.SampleAtTime(CoincidentTime, Location, Yaw, Velocity));
	TestTrue(TEXT("Coincident snapshots give a finite location"), !Location.ContainsNaN());
	TestEqual(TEXT("Zero span resolves to the earlier snapshot of the pair"), Location, AlongX(EarlierCoincidentX));

	return true;
}

} // namespace UE::MassCharacters::Tests::BufferedInterp

#endif // WITH_DEV_AUTOMATION_TESTS
