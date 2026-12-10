// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HAL/FileManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logging/ValidatorLogCapture.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace ValidatorLogCaptureTestPrivate
{
	static FString TempDirectory()
	{
		return FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("ValidatorLogCaptureTest"), FGuid::NewGuid().ToString());
	}

	static FString ReadFile(const FString& InFile)
	{
		FString Contents;
		FFileHelper::LoadFileToString(Contents, *InFile);
		return Contents;
	}
}

GROUP_TEST_CASE("ValidatorLogCaptureTest", "SubmitTool::ValidatorLogCapture::KeepsResultsAndWarningsByTag", "[SubmitTool][ValidatorLogCapture]")
{
	FValidatorLogCapture Capture(FString{});
	UE_LOGF(LogValidatorsResult, Log, "[Preflight Root Cause (ARCADE)] ARCADE attributed every failed preflight to something other than your change.");
	UE_LOGF(LogValidators, Log, "[Preflight Root Cause (ARCADE)] ARCADE is still investigating job 6b07, waiting...");
	UE_LOGF(LogValidators, Warning, "[Preflight Root Cause (ARCADE)] ARCADE returned HTTP 503 for job 6b07");
	UE_LOGF(LogValidatorsResult, Log, "[Bughawk Code Review] Review queued.");
	UE_LOGF(LogValidatorsResult, Log, "A line with no validator tag.");
	UE_LOGF(LogSubmitTool, Warning, "[Preflight Root Cause (ARCADE)] Another category.");

	const TArray<FValidatorLogCapture::FLine> Lines = Capture.TakeLines(TEXT("Preflight Root Cause (ARCADE)"), {});
	REQUIRE(Lines.Num() == 2);
	CHECK_EQUALS(TEXT("The result line is kept"), Lines[0].Text, FString(TEXT("[Preflight Root Cause (ARCADE)] ARCADE attributed every failed preflight to something other than your change.")));
	CHECK_EQUALS(TEXT("The result line keeps its level"), static_cast<int32>(Lines[0].Verbosity), static_cast<int32>(ELogVerbosity::Log));
	CHECK_EQUALS(TEXT("The LogValidators warning is kept"), Lines[1].Text, FString(TEXT("[Preflight Root Cause (ARCADE)] ARCADE returned HTTP 503 for job 6b07")));
	CHECK_EQUALS(TEXT("The warning keeps its level"), static_cast<int32>(Lines[1].Verbosity), static_cast<int32>(ELogVerbosity::Warning));

	const TArray<FValidatorLogCapture::FLine> Other = Capture.TakeLines(TEXT("Bughawk Code Review"), {});
	REQUIRE(Other.Num() == 1);
	CHECK_EQUALS(TEXT("Another validator's line goes to that validator"), Other[0].Text, FString(TEXT("[Bughawk Code Review] Review queued.")));

	CHECK_EQUALS(TEXT("A take returns only the lines since the previous one"), Capture.TakeLines(TEXT("Preflight Root Cause (ARCADE)"), {}).Num(), 0);
	CHECK_EQUALS(TEXT("No file is written without a directory"), Capture.GetLogFile(TEXT("Preflight Root Cause (ARCADE)")), FString());
}

GROUP_TEST_CASE("ValidatorLogCaptureTest", "SubmitTool::ValidatorLogCapture::DropsReportedAndRepeatedLines", "[SubmitTool][ValidatorLogCapture]")
{
	// Test mode silences LogSubmitToolDebug; the Horde log parsing markers below need to reach the output.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::Display);
	FValidatorLogCapture Capture(FString{});
	// The reported line logs LogValidators: Error, which Horde would otherwise count as a step error.
	UE_LOGF(LogSubmitToolDebug, Display, "<-- Suspend Log Parsing -->");
	UE_LOGF(LogValidators, Error, "[Tag] Missing #jira");
	UE_LOGF(LogSubmitToolDebug, Display, "<-- Resume Log Parsing -->");
	UE_LOGF(LogValidatorsResult, Log, "[Tag] Not your change: Horde issue 1562971.");
	UE_LOGF(LogValidatorsResult, Log, "[Tag] Not your change: Horde issue 1562971.");

	const TArray<FValidatorLogCapture::FLine> Lines = Capture.TakeLines(TEXT("Tag"), { TEXT("[Tag] Missing #jira") });
	REQUIRE(Lines.Num() == 1);
	CHECK_EQUALS(TEXT("The line already reported is left out, the repeat is listed once"), Lines[0].Text, FString(TEXT("[Tag] Not your change: Horde issue 1562971.")));
}

GROUP_TEST_CASE("ValidatorLogCaptureTest", "SubmitTool::ValidatorLogCapture::WritesTheFullLog", "[SubmitTool][ValidatorLogCapture]")
{
	const FString Directory = ValidatorLogCaptureTestPrivate::TempDirectory();
	FString File;
	{
		FValidatorLogCapture Capture(Directory);
		UE_LOGF(LogValidators, Log, "[UBT Compile] Building target FortniteEditor");
		UE_LOGF(LogValidatorsResult, Log, "[UBT Compile] Compile succeeded.");
		UE_LOGF(LogValidators, Log, "[UBT Compile] Compile succeeded.");
		Capture.TakeLines(TEXT("UBT Compile"), {});
		File = Capture.GetLogFile(TEXT("UBT Compile"));
	}

	CHECK_EQUALS_SENSITIVE(TEXT("The file is named after the validator"), FPaths::GetCleanFilename(File), FString(TEXT("UBT Compile.log")));
	CHECK_EQUALS_SENSITIVE(TEXT("Every line is written once, a line logged to both categories once"), ValidatorLogCaptureTestPrivate::ReadFile(File),
		FString(TEXT("Log: [UBT Compile] Building target FortniteEditor\nLog: [UBT Compile] Compile succeeded.\n")));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
}

GROUP_TEST_CASE("ValidatorLogCaptureTest", "SubmitTool::ValidatorLogCapture::WritesEachRepeatOfALine", "[SubmitTool][ValidatorLogCapture]")
{
	const FString Directory = ValidatorLogCaptureTestPrivate::TempDirectory();
	FString File;
	{
		FValidatorLogCapture Capture(Directory);
		UE_LOGF(LogValidators, Log, "[Preflight] Checking Horde...");
		UE_LOGF(LogValidatorsResult, Log, "[Preflight] Checking Horde...");
		UE_LOGF(LogValidators, Log, "[Preflight] Checking Horde...");
		UE_LOGF(LogValidatorsResult, Log, "[Preflight] Checking Horde...");
		UE_LOGF(LogValidators, Log, "[Preflight] Waiting");
		UE_LOGF(LogValidators, Log, "[Preflight] Waiting");
		Capture.TakeLines(TEXT("Preflight"), {});
		File = Capture.GetLogFile(TEXT("Preflight"));
	}

	CHECK_EQUALS_SENSITIVE(TEXT("Each poll is written once, a line repeated in one category every time"), ValidatorLogCaptureTestPrivate::ReadFile(File),
		FString(TEXT("Log: [Preflight] Checking Horde...\nLog: [Preflight] Checking Horde...\nLog: [Preflight] Waiting\nLog: [Preflight] Waiting\n")));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
}

GROUP_TEST_CASE("ValidatorLogCaptureTest", "SubmitTool::ValidatorLogCapture::NamesThatMapToOneFileGetTheirOwn", "[SubmitTool][ValidatorLogCapture]")
{
	const FString Directory = ValidatorLogCaptureTestPrivate::TempDirectory();
	FString Slashed;
	FString Underscored;
	{
		FValidatorLogCapture Capture(Directory);
		UE_LOGF(LogValidators, Log, "[Build/A] First");
		UE_LOGF(LogValidators, Log, "[Build_A] Second");
		Capture.TakeLines(TEXT("Build/A"), {});
		Capture.TakeLines(TEXT("Build_A"), {});
		Slashed = Capture.GetLogFile(TEXT("Build/A"));
		Underscored = Capture.GetLogFile(TEXT("Build_A"));
	}

	CHECK_EQUALS_SENSITIVE(TEXT("The first name takes the file"), FPaths::GetCleanFilename(Slashed), FString(TEXT("Build_A.log")));
	CHECK_EQUALS_SENSITIVE(TEXT("The second gets a suffix"), FPaths::GetCleanFilename(Underscored), FString(TEXT("Build_A_2.log")));
	CHECK_EQUALS_SENSITIVE(TEXT("The first log keeps its line"), ValidatorLogCaptureTestPrivate::ReadFile(Slashed), FString(TEXT("Log: [Build/A] First\n")));
	CHECK_EQUALS_SENSITIVE(TEXT("The second log has its own"), ValidatorLogCaptureTestPrivate::ReadFile(Underscored), FString(TEXT("Log: [Build_A] Second\n")));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
}

#endif // WITH_LOW_LEVEL_TESTS
