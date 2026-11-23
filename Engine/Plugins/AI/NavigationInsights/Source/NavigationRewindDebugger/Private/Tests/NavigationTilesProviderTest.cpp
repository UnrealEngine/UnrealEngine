// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationTilesTrace.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "TraceServices/Model/AnalysisSession.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBandwidthWindowTest,
	"System.Navigation.Insights.Rewind.Polygons.BandwidthWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBandwidthWindowTest::RunTest(const FString& Parameters)
{
	FNavigationTilesProvider Provider;
	const auto AppendAndExpect = [this, &Provider](double Time, uint64 Kilobytes, double Expected)
	{
		FNavigationStateEvent Event;
		Event.Time = Time;
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PayloadBytes = Kilobytes * 1024;
		Event.Polygons = Polygons;
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.Append(MoveTemp(Event));
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TestEqual(TEXT("Accepted bytes in the inclusive one-second timestamp window"), Provider.GetKBPerSecond(), Expected);
	};
	AppendAndExpect(0., 1, 1.);
	AppendAndExpect(1., 2, 3.);
	{
		TraceServices::FProviderEditScopeLock Edit(Provider);
		FNavigationStateEvent Removal;
		Removal.Time = -100.;
		Removal.TileState = ENavigationTileState::Removed;
		Provider.Append(MoveTemp(Removal));
	}
	AppendAndExpect(1., 4, 7.);
	AppendAndExpect(2., 8, 14.);
	AppendAndExpect(0.5, 16, 17.);
	AppendAndExpect(1.5, 32, 54.);
	AppendAndExpect(4., 64, 64.);
	AppendAndExpect(1., 128, 151.);
	AppendAndExpect(2., 256, 430.);
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("Every accepted snapshot contributes once"), Provider.GetTilesReceived(), uint64(9));
	TestEqual(TEXT("Cumulative bytes include delayed snapshots"), Provider.GetBytesReceived(), uint64(511 * 1024));
	uint64 Cursor = 0;
	uint64 EventsRead = 0;
	Provider.ReadEvents(Cursor, [&EventsRead](const FNavigationStateEvent& Event)
	{
		++EventsRead;
	});
	TestEqual(TEXT("Statistics retain all snapshots and the interleaved removal"), EventsRead, uint64(10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBandwidthDenseTest,
	"System.Navigation.Insights.Rewind.Polygons.DenseBandwidthAccounting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBandwidthDenseTest::RunTest(const FString& Parameters)
{
	constexpr int32 SnapshotCount = 4096;
	constexpr bool SameTimeCases[] = {true, false};
	for (const bool bSameTime : SameTimeCases)
	{
		FNavigationTilesProvider Provider;
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			for (int32 SnapshotIndex = 0; SnapshotIndex < SnapshotCount; ++SnapshotIndex)
			{
				const double Time = bSameTime ? 1. : static_cast<double>(SnapshotIndex) / (2 * SnapshotCount);
				FNavigationStateEvent Event;
				Event.Time = Time;
				TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
				Polygons->PayloadBytes = 1024;
				Event.Polygons = Polygons;
				Provider.Append(MoveTemp(Event));
				FNavigationStateEvent Settings;
				Settings.Time = Time;
				Settings.Kind = ENavigationRecordKind::Info;
				Provider.Append(MoveTemp(Settings));
			}
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TestEqual(TEXT("Dense snapshots retain the exact byte total"), Provider.GetKBPerSecond(), double(SnapshotCount));
		if (bSameTime)
		{
			TestTrue(TEXT("A same-time burst uses bounded timestamp-index work"),
				Provider.GetBandwidthNodeVisits() <= uint64(3 * SnapshotCount));
		}
		else
		{
			TestTrue(TEXT("Distinct timestamps use bounded tree walks rather than prior event visits"),
				Provider.GetBandwidthNodeVisits() <= uint64(64 * SnapshotCount));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBandwidthPermutationTest,
	"System.Navigation.Insights.Rewind.Polygons.OutOfOrderBandwidthAccounting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBandwidthPermutationTest::RunTest(const FString& Parameters)
{
	FNavigationTilesProvider Provider;
	constexpr int32 TimestampCount = 256;
	TArray<uint64> BytesAtTime;
	BytesAtTime.SetNumZeroed(TimestampCount);
	for (int32 AppendIndex = 0; AppendIndex < TimestampCount; ++AppendIndex)
	{
		const int32 TimestampIndex = (AppendIndex * 73) % TimestampCount;
		FNavigationStateEvent Event;
		Event.Time = static_cast<double>(TimestampIndex) / 128.;
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PayloadBytes = uint64(TimestampIndex + 1) * 64;
		BytesAtTime[TimestampIndex] = Polygons->PayloadBytes;
		Event.Polygons = Polygons;
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.Append(MoveTemp(Event));
		}
		uint64 ExpectedBytes = 0;
		for (int32 WindowIndex = FMath::Max(0, TimestampIndex - 128); WindowIndex <= TimestampIndex; ++WindowIndex)
		{
			ExpectedBytes += BytesAtTime[WindowIndex];
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TestEqual(TEXT("Every delayed append excludes future timestamps and includes both window boundaries"),
			Provider.GetKBPerSecond(), static_cast<double>(ExpectedBytes) / 1024.);
	}
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestTrue(TEXT("Arbitrary insertion order retains bounded tree walks"),
		Provider.GetBandwidthNodeVisits() <= uint64(64 * TimestampCount));
	return true;
}

#endif
