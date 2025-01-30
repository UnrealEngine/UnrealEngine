// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencedImageTrackInfo.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MetaHuman::Private
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FFindFirstCommonFrameNumberTest_Empty,
	"MetaHuman.Capture.CaptureData.FindFirstCommonFrameNumber.Empty",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter
)
bool FFindFirstCommonFrameNumberTest_Empty::RunTest(const FString& InParameters)
{
	const TArray<FSequencedImageTrackInfo> SequencedImageTrackInfos;

	const int32 FirstCommonFrameNumber = FindFirstCommonFrameNumber(SequencedImageTrackInfos);
	UTEST_EQUAL("First frame in all tracks", FirstCommonFrameNumber, -1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FFindFirstCommonFrameNumberTest_SameValues,
	"MetaHuman.Capture.CaptureData.FindFirstCommonFrameNumber.SameValues",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter
)
bool FFindFirstCommonFrameNumberTest_SameValues::RunTest(const FString& InParameters)
{
	const TArray<FSequencedImageTrackInfo> SequencedImageTrackInfos
	{
		{
			FFrameRate(1'000, 1'000),
			TRange<FFrameNumber>(4, 18)
		},
		{
			FFrameRate(1'000, 1'000),
			TRange<FFrameNumber>(4, 20)
		},
	};

	const int32 FirstCommonFrameNumber = FindFirstCommonFrameNumber(SequencedImageTrackInfos);
	UTEST_EQUAL("First frame in all tracks", FirstCommonFrameNumber, 4);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FFindFirstCommonFrameNumberTest_DifferentValues,
	"MetaHuman.Capture.CaptureData.FindFirstCommonFrameNumber.DifferentValues",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter
)
bool FFindFirstCommonFrameNumberTest_DifferentValues::RunTest(const FString& InParameters)
{
	const TArray<FSequencedImageTrackInfo> SequencedImageTrackInfos
	{
		{
			FFrameRate(1'000, 1'000),
			TRange<FFrameNumber>(9, 18)
		},
		{
			FFrameRate(1'000, 1'000),
			TRange<FFrameNumber>(4, 16)
		},
	};

	const int32 FirstCommonFrameNumber = FindFirstCommonFrameNumber(SequencedImageTrackInfos);
	UTEST_EQUAL("First frame in all tracks", FirstCommonFrameNumber, 9);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FFindFirstCommonFrameNumberTest_NoOverlap,
	"MetaHuman.Capture.CaptureData.FindFirstCommonFrameNumber.NoOverlap",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter
)
bool FFindFirstCommonFrameNumberTest_NoOverlap::RunTest(const FString& InParameters)
{
	const TArray<FSequencedImageTrackInfo> SequencedImageTrackInfos
	{
		{
			FFrameRate(1'000, 1'000),
			TRange<FFrameNumber>(9, 18)
		},
		{
			FFrameRate(1'000, 1'000),
			TRange<FFrameNumber>(24, 36)
		},
	};

	const int32 FirstCommonFrameNumber = FindFirstCommonFrameNumber(SequencedImageTrackInfos);
	UTEST_EQUAL("First frame in all tracks", FirstCommonFrameNumber, -1);

	return true;
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
