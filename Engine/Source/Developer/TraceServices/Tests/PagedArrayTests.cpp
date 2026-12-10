// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Algo/BinarySearch.h"
#include "Common/PagedArray.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Interval.h"
#include "Tests/TestHarnessAdapter.h"
#include "Tests/TraceServicesTestNames.h"
#include "TraceServices/Containers/SlabAllocator.h"

namespace UE::Insights::Tests
{

TEST_CASE_NAMED(
	FPagedArrayFilteringTest,
	TRACESERVICES_TEST_NAME("PagedArrayFiltering"),
	"[EditorContext][ProgramContext][EngineFilter]")
{
	using namespace TraceServices;

	TArray<int32> Integers{ 0,1,2,3,4,5,6,7,8,9,10 };
	TArray<int32> Integer{ 1 };

	//first element >= Value
	CHECK_MESSAGE(TEXT("First index of element found in range"), Algo::LowerBound(Integers, 4) == 4);
	CHECK_MESSAGE(TEXT("First index of element not in range"), Algo::LowerBound(Integers, 100) == 11);
	//first element > Value
	CHECK_MESSAGE(TEXT("Upper bound value found in range"), Algo::UpperBound(Integers, 4) == 5);
	CHECK_MESSAGE(TEXT("Upper bound value not found in range"), Algo::UpperBound(Integers, 100) == 11);

	CHECK_MESSAGE(TEXT("Upper bound value found in single-item range"), Algo::UpperBound(Integer, 10) == 1);

	FSlabAllocator Allocator(32 << 20);
	int32 PageSize = 4;

	struct FTimeRegion
	{
		double BeginTime;
		double EndTime;
	};

	TPagedArray<FTimeRegion> EmptyLane(Allocator, PageSize);

	TPagedArray<FTimeRegion> OneItemLane(Allocator, PageSize);
	OneItemLane.EmplaceBack(FTimeRegion{ 1.0, 2.0 });

	TPagedArray<FTimeRegion> TestLane(Allocator, PageSize);
	TestLane.EmplaceBack(FTimeRegion{ 1.0, 2.0 });
	TestLane.EmplaceBack(FTimeRegion{ 3.0, 4.0 });
	TestLane.EmplaceBack(FTimeRegion{ 5.0, 6.0 });
	TestLane.EmplaceBack(FTimeRegion{ 7.0, 8.0 });
	TestLane.EmplaceBack(FTimeRegion{ 9.0, 10.0 });
	TestLane.EmplaceBack(FTimeRegion{ 11.0, 12.0 });
	TestLane.EmplaceBack(FTimeRegion{ 13.0, 14.0 });

	FInt32Interval Result;
	auto BeginProj = [](const FTimeRegion& Region) { return Region.BeginTime; };
	auto EndProj = [](const FTimeRegion& Region) { return Region.EndTime; };

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(EmptyLane, -10.0, 0.0, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("No overlaps for empty range"), Result == FInt32Interval(-1, -1));

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(OneItemLane, -10.0, 10.0, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("Overlap is interval is larger than element-range"), Result == FInt32Interval(0, 0));

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, -10.0, 0.0, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("No overlaps for interval before element-range"), Result == FInt32Interval(-1, -1));

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 100.0, 200.0, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("No overlaps for interval after element-range"), Result == FInt32Interval(-1, -1));

	//partially overlapping begin
	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 0, 5, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("Overlaps for interval earlier to inside element-range"), Result == FInt32Interval(0, 2));

	// full inside
	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 4, 8, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("Overlaps for interval inside element-range"), Result == FInt32Interval(2, 3));

	//partially overlapping end
	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 11.3, 100, BeginProj, EndProj);
	CHECK_MESSAGE(TEXT("Overlaps for interval inside to after element-range"), Result == FInt32Interval(5, 6));
}

} // namespace UE::Insights::Tests

#endif // WITH_TESTS
