// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Temporary.Diagnostics.log_level.gen.h"
#include "Temporary.Testing.test_reporter.gen.h"
#include "Temporary.Testing.test_result.gen.h"
#include "VerseString.h"
template<typename ObjectType>
class TNonNullPtr;
class UObject;
namespace verse
{
	class message;

}
namespace verse
{
	class test_reporter_category;
	class test_reporter_sub_category;
	class test_reporter_message;
	struct test_reporter_result_data;

	class test_reporter : public UObject
	{
		TEST_REPORTER_BODY()
	public:
		// Verse API
		void Reset();
		void Log(verse::string const& Message, TOptional<Elog_level> const& Level);
		void Log(TNonNullPtr<verse::message> Message, TOptional<Elog_level> const& Level);
		void ReportTestPassed(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestPassed(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestFailed(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestFailed(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestSkipped(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestSkipped(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestBlocked(verse::string const& Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestBlocked(TNonNullPtr<verse::message> Message, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestResult(verse::string const& Message, Etest_result Result, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void ReportTestResult(TNonNullPtr<verse::message> Message, Etest_result Result, TOptional<verse::string> const& Category, TOptional<verse::string> const& SubCategory, TOptional<double> const& StartTimeSec, TOptional<double> const& DurationSec);
		void PrintSummary(TOptional<Elog_level> const& Level);
		void PrintSummaryJson();

		TVal<verse::string> Name;
		TVal<Elog_level> DefaultLevel;

	private:
		FString GetOptionalString(TOptional<verse::string> const& OptionalString, FString DefaultString);
		FString GetResultString(Etest_result Result);

		TArray<FString> GetSummaryFStrings(Elog_level Level);
		TArray<verse::string> GetSummaryStrings(TOptional<Elog_level> const& Level);

		TMap<FString, TSharedPtr<test_reporter_category>> ReportedTests;

		TArray<FString> GetMessageDataByType(TSharedPtr<test_reporter_sub_category> SubCategory, Etest_result ResultType, Elog_level Level);
		TArray<FString> GetResultMessageLines(TSharedPtr<test_reporter_sub_category> SubCategory, Elog_level Level);

		TSharedPtr<test_reporter_category> LookupOrCreateCategory(FString CategoryStr);
		TSharedPtr<test_reporter_sub_category> LookupOrCreateCategory(TSharedPtr<test_reporter_category> Category, FString SubCategoryStr);
	};

	//Used to store SubCategory data and helpers
	class test_reporter_category
	{
	public:
		test_reporter_category(FString CategoryName) :
			Name(CategoryName){}

		test_reporter_category() = default;

		FString Name;
		TMap<FString, TSharedPtr<test_reporter_sub_category>> SubCategoriesMap;
	};

	//Used to store Result data and helpers
	class test_reporter_sub_category
	{
	public:
		test_reporter_sub_category(TSharedPtr<test_reporter_category> NewCategory, FString SubCategoryName) :
			Name(SubCategoryName) {}

		test_reporter_sub_category() = default;

		FString Name;
		TArray<test_reporter_result_data> Results;
		TSharedPtr<test_reporter_category> Category;

		void GetPassedSkippedFailedCount(uint32& Passed, uint32& Skipped, uint32& Failed, uint32& Blocked);
		FString GetResultCountString();

	};

	//Used as a container for result data
	struct test_reporter_result_data
	{
		FString ContextString;
		Etest_result ResultType;
		double StartTimeSec = 0.0;
		double DurationSec = 0.0;

		test_reporter_result_data(FString NewContextString, Etest_result NewResultType, const double NewStartTimeSec, const double NewDurationSec) :
			ContextString(NewContextString),
			ResultType(NewResultType),
			StartTimeSec(NewStartTimeSec),
			DurationSec(NewDurationSec) {}
	};

	// Used in helper functions only
	struct report_result_count
	{
		uint32 Passed = 0;
		uint32 Failed = 0;
		uint32 Skipped = 0;
		uint32 Blocked = 0;
		uint32 Total = 0;
	};

}