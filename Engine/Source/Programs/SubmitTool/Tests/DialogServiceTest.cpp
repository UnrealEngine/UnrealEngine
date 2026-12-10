// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/DialogService.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	const TArray<FString> YesNo = { TEXT("Yes"), TEXT("No") };

	/// A headless dialog service under -request-input with InAnswers, recording the questions it reports.
	struct FFixture
	{
		explicit FFixture(TMap<FString, FString> InAnswers)
			: Dialogs(MakeShared<FNullDialogService>(/*bInRequestInput*/ true, MoveTemp(InAnswers)))
		{
			Dialogs->OnInputRequested.AddLambda([this](const FInputRequest& InRequest) { Requests.Add(InRequest); });
		}

		TSharedRef<FNullDialogService> Dialogs;
		TArray<FInputRequest> Requests;
	};

	/// Loads InContent as an answers file and deletes it.
	bool LoadAnswersFrom(const FString& InContent, TMap<FString, FString>& OutAnswers, FString& OutError)
	{
		const FString Path = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("SubmitToolAnswers"), TEXT(".json"));
		CHECK(FFileHelper::SaveStringToFile(InContent, *Path));
		const bool bLoaded = FNullDialogService::LoadAnswers(Path, OutAnswers, OutError);
		IFileManager::Get().Delete(*Path);
		return bLoaded;
	}
}

GROUP_TEST_CASE("DialogServiceTest", "SubmitTool::Logic::FNullDialogService::Answer::PicksTheAnsweredOption", "[SubmitTool][Logic][FNullDialogService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FFixture Fixture({ { TEXT("Shelve changes"), TEXT("no") } });

	const EDialogFactoryResult First = Fixture.Dialogs->ShowDialog(FText::FromString(TEXT("Shelve changes")), FText::FromString(TEXT("Shelve?")), YesNo);
	const EDialogFactoryResult Again = Fixture.Dialogs->ShowDialog(FText::FromString(TEXT("Shelve changes")), FText::FromString(TEXT("Shelve?")), YesNo);

	CHECK_EQUALS(TEXT("The answer picks its option, ignoring case"), First == EDialogFactoryResult::SecondButton, true);
	CHECK_EQUALS(TEXT("The answer holds every time the dialog appears"), Again == EDialogFactoryResult::SecondButton, true);
	CHECK_EQUALS(TEXT("An answered dialog is not asked"), Fixture.Requests.Num(), 0);
}

GROUP_TEST_CASE("DialogServiceTest", "SubmitTool::Logic::FNullDialogService::Answer::AsksWhenTheAnswerNamesNoOption", "[SubmitTool][Logic][FNullDialogService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FFixture Fixture({ { TEXT("Shelve changes"), TEXT("Maybe") } });

	const EDialogFactoryResult Result = Fixture.Dialogs->ShowDialog(FText::FromString(TEXT("Shelve changes")), FText::FromString(TEXT("Shelve?")), YesNo);

	CHECK_EQUALS(TEXT("Closed unanswered"), Result == EDialogFactoryResult::ClosedWithX, true);
	CHECK_EQUALS(TEXT("Asked as if there were no answer"), Fixture.Requests.Num() == 1 && Fixture.Requests[0].Id.Equals(TEXT("Shelve changes"), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("DialogServiceTest", "SubmitTool::Logic::FNullDialogService::Answer::AsksOtherDialogs", "[SubmitTool][Logic][FNullDialogService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FFixture Fixture({ { TEXT("Shelve changes"), TEXT("Yes") } });

	const EDialogFactoryResult Result = Fixture.Dialogs->ShowDialog(FText::FromString(TEXT("Delete shelf")), FText::FromString(TEXT("Delete?")), YesNo);
	const EDialogFactoryResult Acknowledged = Fixture.Dialogs->ShowDialog(FText::FromString(TEXT("Notice")), FText::FromString(TEXT("Done.")), { TEXT("Ok") });

	CHECK_EQUALS(TEXT("A dialog without an answer is closed unanswered"), Result == EDialogFactoryResult::ClosedWithX, true);
	CHECK_EQUALS(TEXT("A single button is still acknowledged"), Acknowledged == EDialogFactoryResult::FirstButton, true);
	CHECK_EQUALS(TEXT("Only the unanswered question is asked"), Fixture.Requests.Num() == 1 && Fixture.Requests[0].Id.Equals(TEXT("Delete shelf"), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("DialogServiceTest", "SubmitTool::Logic::FNullDialogService::LoadAnswers", "[SubmitTool][Logic][FNullDialogService]")
{
	TMap<FString, FString> Answers;
	FString Error;

	CHECK(LoadAnswersFrom(TEXT("{\"Shelve changes\": \"Yes\", \"Pick one\": \"B\"}"), Answers, Error));
	CHECK_EQUALS(TEXT("Both answers are read"), Answers.Num() == 2 && Answers.FindRef(TEXT("Shelve changes")).Equals(TEXT("Yes"), ESearchCase::CaseSensitive) && Answers.FindRef(TEXT("Pick one")).Equals(TEXT("B"), ESearchCase::CaseSensitive), true);

	CHECK_FALSE(LoadAnswersFrom(TEXT("[\"Yes\"]"), Answers, Error));
	CHECK_EQUALS(TEXT("An array is not an object"), Error.EndsWith(TEXT("' is not a JSON object"), ESearchCase::CaseSensitive), true);
	CHECK_FALSE(LoadAnswersFrom(TEXT("{\"Shelve changes\": true}"), Answers, Error));
	CHECK_EQUALS(TEXT("The error names the entry"), Error.StartsWith(TEXT("the answer for 'Shelve changes' in '"), ESearchCase::CaseSensitive) && Error.EndsWith(TEXT("' is not a string"), ESearchCase::CaseSensitive), true);
	CHECK_FALSE(LoadAnswersFrom(TEXT("not json"), Answers, Error));
	CHECK_EQUALS(TEXT("Text that is not JSON is not an object"), Error.EndsWith(TEXT("' is not a JSON object"), ESearchCase::CaseSensitive), true);

	const FString Missing = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("SubmitToolAnswers"), TEXT(".json"));
	CHECK_FALSE(FNullDialogService::LoadAnswers(Missing, Answers, Error));
	CHECK_EQUALS(TEXT("The error names the file"), Error.Equals(FString::Printf(TEXT("cannot read '%s'"), *Missing), ESearchCase::CaseSensitive), true);
}

#endif
