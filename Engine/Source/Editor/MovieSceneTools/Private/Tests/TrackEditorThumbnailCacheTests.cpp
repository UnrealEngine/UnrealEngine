// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/IntPoint.h"
#include "Math/Range.h"
#include "Math/RangeBound.h"
#include "Misc/AutomationTest.h"
#include "MovieSceneToolsUserSettings.h"
#include "Templates/SharedPointer.h"
#include "TrackEditorThumbnail/TrackEditorThumbnail.h"
#include "TrackEditorThumbnail/TrackEditorThumbnailPool.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Sequencer::TrackEditorThumbnailCacheTests
{

/** Never draws anything: the test only checks which thumbnails the cache lays out, not their contents */
struct FStubThumbnailClient : ICustomThumbnailClient
{
};

} // namespace UE::Sequencer::TrackEditorThumbnailCacheTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrackEditorThumbnailCacheOpenRangeTest
	, "System.Engine.Sequencer.Thumbnails.OpenRangeDoesNotAssert"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTrackEditorThumbnailCacheOpenRangeTest::RunTest(const FString& InParameters)
{
	using namespace UE::Sequencer::TrackEditorThumbnailCacheTests;

	const TRange<double> VisibleRange(0.0, 10.0);
	const FIntPoint AllottedSize(100, 50);
	const FIntPoint DesiredSize(32, 18);

	// Declared before the cache so it outlives it: the cache unregisters its thumbnails from the pool on destruction
	const TSharedRef<FTrackEditorThumbnailPool> Pool = MakeShared<FTrackEditorThumbnailPool>(nullptr);
	FStubThumbnailClient Client;
	FTrackEditorThumbnailCache Cache(Pool, &Client);

	// Unbounded camera cut and shot sections report an open total range. The cache cannot lay out thumbnails over it,
	// and must not ask it for its size. Times are spaced past the cache's 0.25s recompute throttle.
	Cache.Update(TRange<double>(0.0, TRangeBound<double>::Open()), VisibleRange, AllottedSize, DesiredSize, EThumbnailQuality::Normal, 1.0);
	UTEST_EQUAL(TEXT("No thumbnails for an open upper bound"), Cache.GetThumbnails().Num(), 0);

	Cache.Update(TRange<double>(TRangeBound<double>::Open(), 10.0), VisibleRange, AllottedSize, DesiredSize, EThumbnailQuality::Normal, 2.0);
	UTEST_EQUAL(TEXT("No thumbnails for an open lower bound"), Cache.GetThumbnails().Num(), 0);

	// Bounding the section again compares against the previous, open, range
	Cache.Update(TRange<double>(0.0, 10.0), VisibleRange, AllottedSize, DesiredSize, EThumbnailQuality::Normal, 3.0);
	UTEST_TRUE(TEXT("Thumbnails are generated once the range is bounded again"), Cache.GetThumbnails().Num() > 0);

	Cache.Update(TRange<double>(0.0, TRangeBound<double>::Open()), VisibleRange, AllottedSize, DesiredSize, EThumbnailQuality::Normal, 4.0);
	UTEST_EQUAL(TEXT("Thumbnails are dropped when the range opens up again"), Cache.GetThumbnails().Num(), 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
