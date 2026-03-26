// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/LogsToolset.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolCallScriptExceptionHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogLogsToolsetTest, Log, All);

BEGIN_DEFINE_SPEC(FLogsToolsetSpec, "AI.ToolsetRegistry.LogsToolsetSpec",
	ToolsetRegistryTest::Flags)
	FString CallAndCaptureException(const FString& FunctionName, const FString& ParamsJson);
END_DEFINE_SPEC(FLogsToolsetSpec)

FString FLogsToolsetSpec::CallAndCaptureException(
	const FString& FunctionName, const FString& ParamsJson)
{
	ULogsToolset* Toolset = NewObject<ULogsToolset>();
	UFunction* Function = Toolset->GetClass()->FindFunctionByName(*FunctionName);
	if (!TestNotNull("Function", Function)) return {};
	auto ToolCall = MakeShared<UE::ToolsetRegistry::FObjectFunctionToolCall>(Toolset, Function);
	auto Handler = MakeShared<UE::ToolsetRegistry::Internal::FToolCallScriptExceptionHandler>();
	ToolCall->Execute(
		UE::ToolsetRegistry::FObjectFunctionToolCall::FFunctionInputParamsJson(
			TInPlaceType<FString>(), ParamsJson),
		Handler);
	return Handler->GetException();
}

void FLogsToolsetSpec::Define()
{
	Describe(TEXT("GetLogCategories"), [this]()
	{
		It(TEXT("Returns a non-empty sorted list"), [this]()
		{
			UE_LOG(LogLogsToolsetTest, Log, TEXT("GetLogCategories probe"));
			GLog->Flush();

			TArray<FString> Categories = ULogsToolset::GetLogCategories();
			TestTrue("Categories is non-empty", Categories.Num() > 0);

			TArray<FString> Sorted = Categories;
			Sorted.Sort();
			TestEqual("Categories is sorted", Categories, Sorted);
		});

		It(TEXT("Includes the test log category"), [this]()
		{
			UE_LOG(LogLogsToolsetTest, Log, TEXT("Category presence probe"));
			GLog->Flush();

			TArray<FString> Categories = ULogsToolset::GetLogCategories();
			TestTrue("LogLogsToolsetTest is present",
				Categories.Contains(TEXT("LogLogsToolsetTest")));
		});

		It(TEXT("Filter narrows results to matching categories"), [this]()
		{
			UE_LOG(LogLogsToolsetTest, Log, TEXT("Filter probe"));
			GLog->Flush();

			TArray<FString> Filtered = ULogsToolset::GetLogCategories(TEXT("LogLogsToolsetTest"));
			TestTrue("At least one result", Filtered.Num() > 0);
			for (const FString& Category : Filtered)
			{
				TestTrue("Category contains filter string",
					Category.Contains(TEXT("LogLogsToolsetTest"), ESearchCase::IgnoreCase));
			}
		});
	});

	Describe(TEXT("GetLogEntries"), [this]()
	{
		It(TEXT("Returns a non-empty list with no filters"), [this]()
		{
			TArray<FString> Entries = ULogsToolset::GetLogEntries(TEXT(""), TEXT(""), 0);
			TestTrue("Entries is non-empty", Entries.Num() > 0);
		});

		It(TEXT("Filters by category"), [this]()
		{
			UE_LOG(LogLogsToolsetTest, Log, TEXT("Category filter probe"));
			GLog->Flush();

			TArray<FString> Entries = ULogsToolset::GetLogEntries(
				TEXT("LogLogsToolsetTest"), TEXT(""), 0);
			TestTrue("At least one entry", Entries.Num() > 0);
			for (const FString& Entry : Entries)
			{
				TestTrue("Entry contains category prefix",
					Entry.Contains(TEXT("]LogLogsToolsetTest:")));
			}
		});

		It(TEXT("Filters by pattern"), [this]()
		{
			const FString Marker = FString::Printf(
				TEXT("LogsToolsetPatternMarker_%s"), *FGuid::NewGuid().ToString());
			UE_LOG(LogLogsToolsetTest, Log, TEXT("%s"), *Marker);
			GLog->Flush();

			TArray<FString> Entries = ULogsToolset::GetLogEntries(TEXT(""), *Marker, 0);
			if (TestEqual("Exactly one entry matches", Entries.Num(), 1))
			{
				TestTrue("Entry contains marker", Entries[0].Contains(Marker));
			}
		});

		It(TEXT("Pattern matching is case-insensitive"), [this]()
		{
			const FString Marker = FString::Printf(
				TEXT("LogsToolsetCaseMarker_%s"), *FGuid::NewGuid().ToString());
			UE_LOG(LogLogsToolsetTest, Log, TEXT("%s"), *Marker);
			GLog->Flush();

			TArray<FString> Entries = ULogsToolset::GetLogEntries(
				TEXT(""), *Marker.ToLower(), 0);
			TestEqual("Case-insensitive match finds entry", Entries.Num(), 1);
		});

		It(TEXT("Raises an error for an unknown category"), [this]()
		{
			TestTrue("Script error raised",
				CallAndCaptureException(
					TEXT("GetLogEntries"),
					TEXT(R"({"Category": "LogThisCategoryDoesNotExist_XYZ123", "Pattern": "", "MaxEntries": 0})"))
				.Contains(TEXT("not found")));
		});

		It(TEXT("Respects MaxEntries limit"), [this]()
		{
			constexpr int32 Limit = 5;
			TArray<FString> All = ULogsToolset::GetLogEntries(TEXT(""), TEXT(""), 0);
			TArray<FString> Limited = ULogsToolset::GetLogEntries(TEXT(""), TEXT(""), Limit);
			TestTrue("At most MaxEntries returned", Limited.Num() <= Limit);
			if (All.Num() >= Limit)
			{
				TestEqual("Returns the most recent entries",
					Limited, TArray<FString>(All.GetData() + All.Num() - Limit, Limit));
			}
		});

		It(TEXT("Combines category and pattern filters"), [this]()
		{
			const FString Marker = FString::Printf(
				TEXT("LogsToolsetCombinedMarker_%s"), *FGuid::NewGuid().ToString());
			UE_LOG(LogLogsToolsetTest, Log, TEXT("%s"), *Marker);
			GLog->Flush();

			TArray<FString> Entries = ULogsToolset::GetLogEntries(
				TEXT("LogLogsToolsetTest"), *Marker, 0);
			TestEqual("Exactly one combined match", Entries.Num(), 1);
		});
	});

	Describe(TEXT("GetVerbosity"), [this]()
	{
		It(TEXT("Returns a verbosity string for a known category"), [this]()
		{
			UE_LOG(LogLogsToolsetTest, Log, TEXT("GetVerbosity probe"));
			const FString Verbosity = ULogsToolset::GetVerbosity(TEXT("LogLogsToolsetTest"));
			TestFalse("Verbosity is non-empty", Verbosity.IsEmpty());
		});

		It(TEXT("Returns empty string for an unknown category"), [this]()
		{
			const FString Verbosity =
				ULogsToolset::GetVerbosity(TEXT("LogThisCategoryDoesNotExist_XYZ123"));
			TestTrue("Returns empty string for unknown category", Verbosity.IsEmpty());
		});

		It(TEXT("Raises an error for an unknown category"), [this]()
		{
			TestTrue("Script error raised",
				CallAndCaptureException(
					TEXT("GetVerbosity"),
					TEXT(R"({"Category": "LogThisCategoryDoesNotExist_XYZ123"})"))
				.Contains(TEXT("not found")));
		});

		It(TEXT("Raises an error for an empty category"), [this]()
		{
			TestTrue("Script error raised",
				CallAndCaptureException(
					TEXT("GetVerbosity"),
					TEXT(R"({"Category": ""})"))
				.Contains(TEXT("Category cannot be empty")));
		});
	});

	Describe(TEXT("SetVerbosity"), [this]()
	{
		It(TEXT("Can round-trip a verbosity change"), [this]()
		{
			const FString Category = TEXT("LogLogsToolsetTest");
			const FString Original = ULogsToolset::GetVerbosity(Category);
			if (!TestFalse("Category verbosity is readable", Original.IsEmpty()))
			{
				return;
			}

			ULogsToolset::SetVerbosity(Category, TEXT("Warning"));
			TestEqual("Verbosity set to Warning",
				ULogsToolset::GetVerbosity(Category), FString(TEXT("Warning")));

			ULogsToolset::SetVerbosity(Category, Original);
			TestEqual("Verbosity restored",
				ULogsToolset::GetVerbosity(Category), Original);
		});

		It(TEXT("Raises an error for an empty category"), [this]()
		{
			TestTrue("Script error raised",
				CallAndCaptureException(
					TEXT("SetVerbosity"),
					TEXT(R"({"Category": "", "Verbosity": "Log"})"))
				.Contains(TEXT("Category cannot be empty")));
		});

		It(TEXT("Raises an error for an invalid verbosity"), [this]()
		{
			TestTrue("Script error raised",
				CallAndCaptureException(
					TEXT("SetVerbosity"),
					TEXT(R"({"Category": "LogLogsToolsetTest", "Verbosity": "NotAVerbosity"})"))
				.Contains(TEXT("is not a valid verbosity level")));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
