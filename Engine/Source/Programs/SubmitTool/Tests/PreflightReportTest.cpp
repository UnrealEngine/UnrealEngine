// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Models/PreflightData.h"

namespace PreflightReportTestConstants
{
	static const FString FingerprintReport = TEXT("preflight-shelf-fingerprint");
	static const FString OtherReport = TEXT("Gauntlet Step Details");

	static FPFReport MakeReport(const FString& InName, const FString& InContent)
	{
		FPFReport Report;
		Report.Name = InName;
		Report.Placement = TEXT("Panel");
		Report.Content = InContent;
		return Report;
	}
}

using namespace PreflightReportTestConstants;

GROUP_TEST_CASE("PreflightReportTest", "SubmitTool::FPreflightData::FindReportContent::NoReports", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	const FPreflightData Preflight;

	CHECK_EQUALS(TEXT("A job with no reports returns nothing"), Preflight.FindReportContent(FingerprintReport) == nullptr, true);
}

GROUP_TEST_CASE("PreflightReportTest", "SubmitTool::FPreflightData::FindReportContent::PicksTheNamedReport", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	FPreflightData Preflight;
	Preflight.Reports.Add(MakeReport(OtherReport, TEXT("ignore me")));
	Preflight.Reports.Add(MakeReport(FingerprintReport, TEXT("F31199A048194130")));

	const FString* Found = Preflight.FindReportContent(FingerprintReport);

	CHECK_EQUALS(TEXT("The named report is found among others"), Found != nullptr, true);
	if (Found != nullptr)
	{
		CHECK_EQUALS(TEXT("The matching report's content is returned"), *Found, FString(TEXT("F31199A048194130")));
	}
}

GROUP_TEST_CASE("PreflightReportTest", "SubmitTool::FPreflightData::FindReportContent::NameIsCaseInsensitive", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	FPreflightData Preflight;
	Preflight.Reports.Add(MakeReport(TEXT("Preflight-Shelf-Fingerprint"), TEXT("F31199A048194130")));

	CHECK_EQUALS(TEXT("Report names match regardless of case"), Preflight.FindReportContent(FingerprintReport) != nullptr, true);
}

GROUP_TEST_CASE("PreflightReportTest", "SubmitTool::FPreflightData::FindReportContent::UnrelatedReportsAreIgnored", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	FPreflightData Preflight;
	Preflight.Reports.Add(MakeReport(OtherReport, TEXT("ignore me")));

	CHECK_EQUALS(TEXT("Another producer's report is not mistaken for ours"), Preflight.FindReportContent(FingerprintReport) == nullptr, true);
}

GROUP_TEST_CASE("PreflightReportTest", "SubmitTool::FPreflightData::FindReportContent::FormatMatchesHorde", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	// Pins the wire format against a value produced by the horde implementation for a real shelf.
	CHECK_EQUALS(TEXT("A fingerprint formats as 16 upper case hex digits"), FString::Printf(TEXT("%016llX"), 0xF31199A048194130ull), FString(TEXT("F31199A048194130")));
	CHECK_EQUALS(TEXT("A small fingerprint is zero padded"), FString::Printf(TEXT("%016llX"), 0x1ull), FString(TEXT("0000000000000001")));
}

#endif
