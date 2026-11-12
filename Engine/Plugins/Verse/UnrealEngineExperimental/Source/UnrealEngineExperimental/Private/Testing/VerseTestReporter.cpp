// Copyright Epic Games, Inc. All Rights Reserved.
#include "Testing/VerseTestReporter.h"
#include "Colors/VerseColor.h"
#include "Diagnostics/DiagnosticsLog.h"
#include "Engine/Engine.h"
#include "ILocalizableMessageModule.h"
#include "ISolarisModule.h"
#include "IVerseModule.h"
#include "LocalizableMessage.h"
#include "LocalizableMessageProcessor.h"
#include "LocalizationContext.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "Localization/VerseMessage.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Templates/NonNullPointer.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseStm.h"
#include "Verse.h"
#include "Temporary.Testing.test_reporter.gen.ipp"
#include "Temporary.Testing.test_result.gen.ipp"
#include "VerseLogging.h"

/*
DECLARE_STATS_GROUP(TEXT("Verse Testing"), STATGROUP_VerseTesting, STATCAT_Advanced);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Time"), STAT_VerseDiagnosticLogTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Localized Time"), STAT_VerseDiagnosticLogLocalizedTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Time Commit Engine Log"), STAT_VerseDiagnosticLogTime_CommitEngineLog, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Time Commit Diagnostic"), STAT_VerseDiagnosticLogTime_CommitDiagnostic, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Callstack Screen Time"), STAT_VerseDiagnosticLogCallstackScreenTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Callstack Screen Time Commit"), STAT_VerseDiagnosticLogCallstackScreenTime_Commit, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Callstack Screen Time Error"), STAT_VerseDiagnosticLogCallstackScreenTime_Error, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Screen Time"), STAT_VerseDiagnosticLogScreenTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Localized Screen Time"), STAT_VerseDiagnosticLogLocalizedScreenTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Screen Time Commit"), STAT_VerseDiagnosticLogScreenTime_Commit, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Screen Time Error"), STAT_VerseDiagnosticLogScreenTime_Error, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Testing Log Screen Time Remote Commit"), STAT_VerseDiagnosticLogRemoteScreenTime_Commit, STATGROUP_VerseDiagnostics);
*/
namespace verse
{
	void test_reporter::Reset()
	{
		ReportedTests.Empty();
		UE_LOGF(LogVerseFramework, VeryVerbose, "%s", __FUNCTION__);
	}

	void test_reporter::Log(verse::string const& Message, TOptional<Elog_level> const& Level)
	{
		FString MessageStr = VerseStringToFString(Message);
		UE_LOGF(LogVerseFramework, VeryVerbose, "%ls", *MessageStr);
	}

	void test_reporter::Log(TNonNullPtr<verse::message> Message, TOptional<Elog_level> const& Level)
	{
		verse::string MessageVerseStr = verse::Verse::Localize(Message);
		Log(MessageVerseStr, Level);
	}

	void test_reporter::ReportTestPassed(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Passed, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestPassed(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Passed, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestFailed(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Failed, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestFailed(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Failed, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestSkipped(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Skipped, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestSkipped(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Skipped, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestBlocked(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Blocked, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestBlocked(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		ReportTestResult(Message, Etest_result::Blocked, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::ReportTestResult(verse::string const& Message, Etest_result Result, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		FString MessageStr = VerseStringToFString(Message);
		FString CategoryStr = GetOptionalString(Category, "");
		FString SubCategoryStr = GetOptionalString(SubCategory, "");
		double StartTimeSecVal = StartTimeSec.Get(0.0);
		double DurationSecVal = DurationSec.Get(0.0);

		if (TSharedPtr<test_reporter_category> TestCategory = LookupOrCreateCategory(CategoryStr))
		{
			if (TSharedPtr<test_reporter_sub_category> NewTestSubCategory = LookupOrCreateCategory(TestCategory, SubCategoryStr))
			{
				NewTestSubCategory->Results.Add(test_reporter_result_data(MessageStr, Result, StartTimeSecVal, DurationSecVal));
			}
		}

		auto EscapeLineBreaks = [](const FString& Text) { return Text.Replace(TEXT("\r"), TEXT("\\r")).Replace(TEXT("\n"), TEXT("\\n")); };
		UE_LOGF(LogVerseFramework, Log, "[%ls] %ls.%ls - %ls (START %.18f DURATION %.18f)",
			*GetResultString(Result),
			*EscapeLineBreaks(ReportedTests[CategoryStr]->Name),
			*EscapeLineBreaks(ReportedTests[CategoryStr]->SubCategoriesMap[SubCategoryStr]->Name),
			*EscapeLineBreaks(MessageStr),
			StartTimeSecVal,
			DurationSecVal);

	}

	void test_reporter::ReportTestResult(TNonNullPtr<verse::message> Message, Etest_result Result, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec)
	{
		verse::string MessageVerseStr = verse::Verse::Localize(Message);
		ReportTestResult(MessageVerseStr, Result, Category, SubCategory, StartTimeSec, DurationSec);
	}

	void test_reporter::PrintSummary(TOptional<Elog_level> const& Level)
	{
		Elog_level SummaryLogLevel = Level ? *Level : DefaultLevel.Get();

		verse::string PrintSummaryString = verse::string("\n");
		const verse::string TitleString = FStringToVerseString(FString::Printf(TEXT("============== %s Results =============="), *VerseStringToFString(Name)));
		PrintSummaryString += TitleString;

		for (verse::string const& SummaryString : GetSummaryStrings(SummaryLogLevel))
		{
			PrintSummaryString += verse::string("\n");
			PrintSummaryString += verse::string(SummaryString);
		}

		DiagnosticUtils::Print(PrintSummaryString, { 0.0 }, NullOpt);
	}

	void test_reporter::PrintSummaryJson()
	{
		FString SummaryJsonString;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> JsonWriter = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR> >::Create(&SummaryJsonString);
		
		JsonWriter->WriteObjectStart();
		JsonWriter->WriteArrayStart(TEXT("TestResults"));

		for (const TPair<FString, TSharedPtr<test_reporter_category>>& CategoryPair : ReportedTests)
		{
			for (const TPair<FString, TSharedPtr<test_reporter_sub_category>>& SubCategoryPair : CategoryPair.Value->SubCategoriesMap)
			{
				for (const test_reporter_result_data& TestResult : SubCategoryPair.Value->Results)
				{

					if(ensureMsgf(CategoryPair.Value && SubCategoryPair.Value, 
						TEXT("Failed to report a test result in test_reporter::PrintSummaryJson due to nullptr test_reporter_category or test_reporter_subcategory")))
					{
						// Meant to follow Horde automation reporting format to categorize test suites/test cases - i.e. TestRunner.TestSuite.TestFunction
						FString TestName = FString::Printf(TEXT("%s.%s.%s"), *VerseStringToFString(Name), *CategoryPair.Key, *SubCategoryPair.Key);

						JsonWriter->WriteObjectStart();
						JsonWriter->WriteValue(TEXT("TestName"), TestName);
						JsonWriter->WriteValue(TEXT("Message"), TestResult.ContextString);
						JsonWriter->WriteValue(TEXT("Result"), GetResultString(TestResult.ResultType));
						JsonWriter->WriteValue(TEXT("StartTimeInSec"), TestResult.StartTimeSec);
						JsonWriter->WriteValue(TEXT("DurationInSec"), TestResult.DurationSec);
						JsonWriter->WriteObjectEnd();
					}
				}
			}
		}
		JsonWriter->WriteArrayEnd();
		JsonWriter->WriteObjectEnd();
		JsonWriter->Close();

		UE_LOGF(LogVerseFramework, Log, "VerseTestReporterResults=%ls", *SummaryJsonString);
	}

	FString test_reporter::GetOptionalString(TOptional<verse::string> const& OptionalString, FString DefaultString)
	{
		FString Str = OptionalString ? VerseStringToFString(*OptionalString) : DefaultString;
		return Str;
	}

	// @wes.gilbert - These are meant to match Horde automation TestPhaseOutcome as a part of Horde Automation v2 test result reporting
	FString test_reporter::GetResultString(Etest_result Result)
	{
		switch (Result)
		{
		case Etest_result::Passed:
			return FString("Success");

		case Etest_result::Failed:
			return FString("Failed");

		case Etest_result::Skipped:
			return FString("Skipped");

		case Etest_result::Blocked:
			return FString("Blocked");

		default:
			return FString("Unknown");
		}
	}

	TArray<FString> test_reporter::GetSummaryFStrings(Elog_level Level)
	{
		TArray<FString> SummaryStrings;

		for (const auto& CategoryPair : ReportedTests)
		{

			for (const auto& SubCategoryPair : CategoryPair.Value->SubCategoriesMap)
			{
				uint32 Passed;
				uint32 Failed;
				uint32 Skipped;
				uint32 Blocked;

				SubCategoryPair.Value->GetPassedSkippedFailedCount(Passed, Skipped, Failed, Blocked);

				FString ResultString = Blocked > 0 ? "BLOCKED" : (Passed == 0 && Failed == 0 && Skipped >= 0) ? "SKIP" : Failed > 0 ? "FAIL" : "PASS";
				double Duration = 0.0;
				for (const test_reporter_result_data& TestResult : SubCategoryPair.Value->Results)
				{
					Duration += TestResult.DurationSec;
				}

				FString SummaryString = FString::Printf(TEXT(" [%s] - %s.%s %s %f sec"), *ResultString, *CategoryPair.Key, *SubCategoryPair.Key, *SubCategoryPair.Value->GetResultCountString(), Duration);

				SummaryStrings.Add(SummaryString);

				if (Level == Elog_level::Verbose)
				{
					SummaryStrings.Append(GetMessageDataByType(SubCategoryPair.Value, Etest_result::Passed, Level));
				}
				SummaryStrings.Append(GetMessageDataByType(SubCategoryPair.Value, Etest_result::Skipped, Level));
				SummaryStrings.Append(GetMessageDataByType(SubCategoryPair.Value, Etest_result::Blocked, Level));
				SummaryStrings.Append(GetMessageDataByType(SubCategoryPair.Value, Etest_result::Failed, Level));

				SummaryStrings.Add(TEXT("---------------------------------------------"));

			}

		}
		return SummaryStrings;
	}

	TArray<verse::string> test_reporter::GetSummaryStrings(TOptional<Elog_level>  const& Level)
	{
		TArray<verse::string> SummaryStrings;

		TVal<Elog_level> LevelValue = Level ? *Level : DefaultLevel.Get(); 

		for (const FString& SummaryString : GetSummaryFStrings(LevelValue))
		{
			SummaryStrings.Add(FStringToVerseString(SummaryString));
		}

		return SummaryStrings;
	}


	TArray<FString> test_reporter::GetMessageDataByType(TSharedPtr<test_reporter_sub_category> SubCategory, Etest_result ResultType, Elog_level Level)
	{
		TArray<FString> MessageStrings;

		//Message, ResultInt, TotalInt
		TMap<FString, int> ResultMap;
		TMap<FString, int> TotalResultMap;

		int TotalResults = SubCategory->Results.Num();
		int ResultTypeCount = 0;

		for (test_reporter_result_data const& ResultData : SubCategory->Results)
		{
			FString ContextString = ResultData.ContextString;

			if (!TotalResultMap.Contains(ContextString))
			{
				TotalResultMap.Add(ContextString, 1);
			}
			else
			{
				TotalResultMap[ContextString]++;
			}

			if (ResultData.ResultType == ResultType)
			{
				ResultTypeCount++;

				if (!ResultMap.Contains(ContextString))
				{
					ResultMap.Add(ContextString, 1);
				}
				else
				{
					ResultMap[ContextString]++;
				}
			}
		}

		MessageStrings.Add(FString::Printf(TEXT("\t[%d/%d %s]"), ResultTypeCount, TotalResults, *GetResultString(ResultType)));

		for (const auto& ResultMessage : ResultMap)
		{
			MessageStrings.Add(FString::Printf(TEXT("\t\t[%d] - %s"), ResultMessage.Value, *ResultMessage.Key));
		}

		return MessageStrings;
	}

	TArray<FString> test_reporter::GetResultMessageLines(TSharedPtr<test_reporter_sub_category> SubCategory, Elog_level Level)
	{
		TArray<FString> MessageStrings;


		TMap<FString, report_result_count> ResultMap;
		for (test_reporter_result_data ResultData : SubCategory->Results)
		{
			FString ContextString = ResultData.ContextString;

			if (!ResultMap.Contains(ContextString))
			{
				ResultMap.Add(ContextString, report_result_count{});
			}

			switch (ResultData.ResultType)
			{
			case Etest_result::Passed:
				ResultMap[ContextString].Passed++;
				break;
			case Etest_result::Skipped:
				ResultMap[ContextString].Skipped++;
				break;
			case Etest_result::Failed:
				ResultMap[ContextString].Failed++;
				break;
			case Etest_result::Blocked:
				ResultMap[ContextString].Blocked++;
				break;
			}

			ResultMap[ContextString].Total++;
		}

		for (auto const& ResultMessage : ResultMap)
		{

			FString MessageResultString = FString::Printf(TEXT("\t\t%s --"), *ResultMessage.Key);

			int TotalMessages = ResultMessage.Value.Total;

			MessageResultString += FString::Printf(TEXT(" [%d/%d %s] "), ResultMessage.Value.Skipped, TotalMessages, *GetResultString(Etest_result::Skipped));
			MessageResultString += FString::Printf(TEXT(" [%d/%d %s] "), ResultMessage.Value.Blocked, TotalMessages, *GetResultString(Etest_result::Blocked));
			MessageResultString += FString::Printf(TEXT(" [%d/%d %s] "), ResultMessage.Value.Passed, TotalMessages, *GetResultString(Etest_result::Passed));
			MessageResultString += FString::Printf(TEXT(" [%d/%d %s] "), ResultMessage.Value.Failed, TotalMessages, *GetResultString(Etest_result::Failed));

			MessageStrings.Add(MessageResultString);
		}

		return MessageStrings;
	}

	void verse::test_reporter_sub_category::GetPassedSkippedFailedCount(uint32& Passed, uint32& Skipped, uint32& Failed, uint32& Blocked)
	{
		uint32 NewPassed = 0, NewSkipped = 0, NewFailed = 0, NewBlocked = 0;

		for (auto const& Result : Results)
		{
			switch (Result.ResultType)
			{
			case Etest_result::Passed:
				NewPassed++;
				break;
			case Etest_result::Skipped:
				NewSkipped++;
				break;
			case Etest_result::Failed:
				NewFailed++;
				break;
			case Etest_result::Blocked:
				NewBlocked++;
				break;
			}
		}

		Passed = NewPassed;
		Skipped = NewSkipped;
		Failed = NewFailed;
		Blocked = NewBlocked;

	}

	FString test_reporter_sub_category::GetResultCountString()
	{
		uint32 Passed, Failed, Skipped, Blocked;
		GetPassedSkippedFailedCount(Passed, Skipped, Failed, Blocked);
		uint32 Total = Passed + Failed + Skipped + Blocked;

		return FString::Printf(TEXT("(%d/%d PASS | %d/%d FAIL | %d/%d SKIP | %d/%d BLOCKED | X/X TIMEOUT)"), Passed, Total, Failed, Total, Skipped, Total, Blocked, Total);
	}

	TSharedPtr<test_reporter_category> test_reporter::LookupOrCreateCategory(FString CategoryStr)
	{
		return ReportedTests.FindOrAdd(CategoryStr, MakeShared<test_reporter_category>(CategoryStr));

	}

	TSharedPtr<test_reporter_sub_category> test_reporter::LookupOrCreateCategory(TSharedPtr<test_reporter_category> Category, FString SubCategoryStr)
	{
		return Category->SubCategoriesMap.FindOrAdd(SubCategoryStr, MakeShared<test_reporter_sub_category>(Category, SubCategoryStr));
	}
} // namespace verse