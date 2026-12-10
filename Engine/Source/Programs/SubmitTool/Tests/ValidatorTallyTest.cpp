// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/Validators/ValidatorBase.h"
#include "HeadlessValidate.h"

namespace ValidatorTallyTestConstants
{
	static const FString Id = TEXT("Bughawk");
	static const FString Name = TEXT("Bughawk Code Review");
	static const TArray<FString> NoneListed;
	static const TArray<FString> IdListed = { TEXT("Bughawk") };

	static const EValidationStates AllStates[] = {
		EValidationStates::Not_Run,
		EValidationStates::Skipped,
		EValidationStates::Not_Applicable,
		EValidationStates::Running,
		EValidationStates::Valid,
		EValidationStates::Failed,
		EValidationStates::Timeout,
		EValidationStates::Queued,
		EValidationStates::Disabled
	};

	/// Case-sensitive: CHECK_EQUALS on TCHAR strings ignores case.
	static bool LabelIs(const TCHAR* InLabel, const TCHAR* InExpected)
	{
		return FCString::Strcmp(InLabel, InExpected) == 0;
	}
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::IsSkipCountedAsFailure::ListedById", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("A skip listed by id counts"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, { TEXT("Other"), TEXT("Bughawk") }), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::IsSkipCountedAsFailure::ListedByName", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("A skip listed by name counts"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, { TEXT("Bughawk Code Review") }), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::IsSkipCountedAsFailure::CaseInsensitive", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("The id matches in another case"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, { TEXT("BUGHAWK") }), true);
	CHECK_EQUALS(TEXT("The name matches in another case"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, { TEXT("bughawk code review") }), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::IsSkipCountedAsFailure::FalseWhenUnlisted", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("An empty list selects nothing"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, NoneListed), false);
	CHECK_EQUALS(TEXT("Another validator's id does not select it"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, { TEXT("Tag") }), false);
	CHECK_EQUALS(TEXT("A partial id does not select it"), IsSkipCountedAsFailure(EValidationStates::Skipped, Id, Name, { TEXT("Bug") }), false);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::IsSkipCountedAsFailure::FalseWhenNotSkipped", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("Valid is not selected"), IsSkipCountedAsFailure(EValidationStates::Valid, Id, Name, IdListed), false);
	CHECK_EQUALS(TEXT("Failed is not selected"), IsSkipCountedAsFailure(EValidationStates::Failed, Id, Name, IdListed), false);
	CHECK_EQUALS(TEXT("Not_Applicable is not selected"), IsSkipCountedAsFailure(EValidationStates::Not_Applicable, Id, Name, IdListed), false);
	CHECK_EQUALS(TEXT("Disabled is not selected"), IsSkipCountedAsFailure(EValidationStates::Disabled, Id, Name, IdListed), false);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::MatchedById", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("An entry naming an id is matched"), GetUnmatchedEntries({ TEXT("Bughawk") }, { TEXT("Tag"), Id }, { TEXT("Tag Validator"), Name }).Num(), 0);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::MatchedByName", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("An entry naming a name is matched"), GetUnmatchedEntries({ TEXT("Bughawk Code Review") }, { Id }, { Name }).Num(), 0);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::CaseInsensitive", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("The id matches in another case"), GetUnmatchedEntries({ TEXT("BUGHAWK") }, { Id }, { Name }).Num(), 0);
	CHECK_EQUALS(TEXT("The name matches in another case"), GetUnmatchedEntries({ TEXT("bughawk code review") }, { Id }, { Name }).Num(), 0);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::MatchedByDisabledId", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("An entry naming only a disabled id is matched"), GetUnmatchedEntries({ TEXT("Bughawk") }, { TEXT("Tag"), Id }, { TEXT("Tag Validator") }).Num(), 0);
	CHECK_EQUALS(TEXT("The disabled id matches in another case"), GetUnmatchedEntries({ TEXT("bughawk") }, { Id }, NoneListed).Num(), 0);
	const TArray<FString> Unmatched = GetUnmatchedEntries({ Name }, { Id }, NoneListed);
	CHECK_EQUALS(TEXT("A disabled validator's name is not matched"), Unmatched.Num() == 1 && Unmatched[0].Equals(Name, ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::LoadedAndDisabledEntriesAreKnown", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("A loaded id and a disabled id leave nothing unknown"), GetUnmatchedEntries({ Id, TEXT("Preflight") }, { Id, TEXT("Preflight") }, { Name }).Num(), 0);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::EmptyEntryIsUnknown", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const TArray<FString> Unmatched = GetUnmatchedEntries({ FString() }, { Id, TEXT("Preflight") }, { Name });
	REQUIRE(Unmatched.Num() == 1);
	CHECK_EQUALS(TEXT("The empty entry is returned"), Unmatched[0].IsEmpty(), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::UnmatchedIsReturned", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const TArray<FString> Unmatched = GetUnmatchedEntries({ TEXT("Bug") }, { Id, Id }, { Name });
	REQUIRE(Unmatched.Num() == 1);
	CHECK_EQUALS(TEXT("A partial id is returned as written"), Unmatched[0].Equals(TEXT("Bug"), ESearchCase::CaseSensitive), true);
	const TArray<FString> NoneMatched = GetUnmatchedEntries({ TEXT("Bughawk") }, NoneListed, NoneListed);
	CHECK_EQUALS(TEXT("Nothing matches when there are no validators"), NoneMatched.Num() == 1 && NoneMatched[0].Equals(TEXT("Bughawk"), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::EmptyListReturnsNothing", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	CHECK_EQUALS(TEXT("An empty list has nothing unmatched"), GetUnmatchedEntries(NoneListed, { Id, Id }, { Name }).Num(), 0);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::GetUnmatchedEntries::MixedReturnsOnlyUnmatchedInOrder", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const TArray<FString> Unmatched = GetUnmatchedEntries({ TEXT("Zeta"), TEXT("Bughawk"), TEXT("Alpha"), TEXT("tag validator") }, { Id, TEXT("Tag") }, { Name, TEXT("Tag Validator") });
	REQUIRE(Unmatched.Num() == 2);
	CHECK_EQUALS(TEXT("The first unmatched entry comes first"), Unmatched[0].Equals(TEXT("Zeta"), ESearchCase::CaseSensitive), true);
	CHECK_EQUALS(TEXT("The second unmatched entry comes second"), Unmatched[1].Equals(TEXT("Alpha"), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::UnlistedMatchesTheInlineRule", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	for (const EValidationStates State : AllStates)
	{
		for (const bool bRequired : { false, true })
		{
			for (const bool bNeedsSubmitDecision : { false, true })
			{
				const bool bPassed = State == EValidationStates::Valid || State == EValidationStates::Skipped || State == EValidationStates::Not_Applicable || State == EValidationStates::Disabled;
				const bool bFailed = State == EValidationStates::Failed || State == EValidationStates::Timeout;
				const TCHAR* ExpectedLabel = bPassed ? TEXT("PASS") : (bFailed ? TEXT("FAIL") : TEXT("----"));

				const FValidatorTally Tally = TallyValidator(State, bRequired, bNeedsSubmitDecision, Id, Name, NoneListed);
				const FString Combination = FString::Printf(TEXT("state %d, required %d, submit decision %d"), static_cast<int32>(State), bRequired ? 1 : 0, bNeedsSubmitDecision ? 1 : 0);
				CHECK_EQUALS(*(Combination + TEXT(": required-not-passed")), Tally.bRequiredNotPassed, bRequired && !bPassed);
				CHECK_EQUALS(*(Combination + TEXT(": required-failed")), Tally.bRequiredFailed, bFailed && bRequired);
				CHECK_EQUALS(*(Combination + TEXT(": optional-failed")), Tally.bOptionalFailed, bFailed && !bRequired);
				CHECK_EQUALS(*(Combination + TEXT(": submit blocker")), Tally.bSubmitBlocker, bFailed || bNeedsSubmitDecision);
				CHECK_EQUALS(*(Combination + TEXT(": label")), LabelIs(Tally.Label, ExpectedLabel), true);
			}
		}
	}
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::ListedSkipOptionalIsOptionalFailedAndBlocker", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const FValidatorTally Tally = TallyValidator(EValidationStates::Skipped, false, false, Id, Name, IdListed);
	CHECK_EQUALS(TEXT("It is an optional failure"), Tally.bOptionalFailed, true);
	CHECK_EQUALS(TEXT("It is not a required failure"), Tally.bRequiredFailed, false);
	CHECK_EQUALS(TEXT("It joins the failed validators"), Tally.IsFailed(), true);
	CHECK_EQUALS(TEXT("It blocks the submit"), Tally.bSubmitBlocker, true);
	CHECK_EQUALS(TEXT("Its label is FAIL"), LabelIs(Tally.Label, TEXT("FAIL")), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::ListedSkipRequiredIsOptionalFailedAndBlocker", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const FValidatorTally Tally = TallyValidator(EValidationStates::Skipped, true, false, Id, Name, IdListed);
	CHECK_EQUALS(TEXT("A required one is an optional failure"), Tally.bOptionalFailed, true);
	CHECK_EQUALS(TEXT("It is not a required failure"), Tally.bRequiredFailed, false);
	CHECK_EQUALS(TEXT("Not counted as required-not-passed"), Tally.bRequiredNotPassed, false);
	CHECK_EQUALS(TEXT("It joins the failed validators"), Tally.IsFailed(), true);
	CHECK_EQUALS(TEXT("It blocks the submit"), Tally.bSubmitBlocker, true);
	CHECK_EQUALS(TEXT("Its label is FAIL"), LabelIs(Tally.Label, TEXT("FAIL")), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::ListedSkipWithSubmitDecisionIsOneOptionalFailure", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const FValidatorTally Tally = TallyValidator(EValidationStates::Skipped, true, true, Id, Name, IdListed);
	CHECK_EQUALS(TEXT("It is an optional failure"), Tally.bOptionalFailed, true);
	CHECK_EQUALS(TEXT("It is not a required failure"), Tally.bRequiredFailed, false);
	CHECK_EQUALS(TEXT("Not counted as required-not-passed"), Tally.bRequiredNotPassed, false);
	CHECK_EQUALS(TEXT("It blocks the submit"), Tally.bSubmitBlocker, true);
	CHECK_EQUALS(TEXT("Its label is FAIL"), LabelIs(Tally.Label, TEXT("FAIL")), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::ListedValidPasses", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	for (const bool bRequired : { false, true })
	{
		const FValidatorTally Tally = TallyValidator(EValidationStates::Valid, bRequired, false, Id, Name, IdListed);
		CHECK_EQUALS(TEXT("It is not failed"), Tally.IsFailed(), false);
		CHECK_EQUALS(TEXT("Not counted as required-not-passed"), Tally.bRequiredNotPassed, false);
		CHECK_EQUALS(TEXT("It does not block the submit"), Tally.bSubmitBlocker, false);
		CHECK_EQUALS(TEXT("Its label is PASS"), LabelIs(Tally.Label, TEXT("PASS")), true);
	}
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::UnlistedSkipPasses", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const FValidatorTally Tally = TallyValidator(EValidationStates::Skipped, true, false, Id, Name, { TEXT("Tag") });
	CHECK_EQUALS(TEXT("It is not failed"), Tally.IsFailed(), false);
	CHECK_EQUALS(TEXT("Not counted as required-not-passed"), Tally.bRequiredNotPassed, false);
	CHECK_EQUALS(TEXT("It does not block the submit"), Tally.bSubmitBlocker, false);
	CHECK_EQUALS(TEXT("Its label is PASS"), LabelIs(Tally.Label, TEXT("PASS")), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::FailedRequiredIsRequiredFailedAndBlocker", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	for (const EValidationStates State : { EValidationStates::Failed, EValidationStates::Timeout })
	{
		const FValidatorTally Tally = TallyValidator(State, true, false, Id, Name, IdListed);
		CHECK_EQUALS(TEXT("It is a required failure"), Tally.bRequiredFailed, true);
		CHECK_EQUALS(TEXT("It is not an optional failure"), Tally.bOptionalFailed, false);
		CHECK_EQUALS(TEXT("Counted as required-not-passed"), Tally.bRequiredNotPassed, true);
		CHECK_EQUALS(TEXT("It blocks the submit"), Tally.bSubmitBlocker, true);
		CHECK_EQUALS(TEXT("Its label is FAIL"), LabelIs(Tally.Label, TEXT("FAIL")), true);
	}
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::FailedOptionalIsOptionalFailedAndBlocker", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	for (const EValidationStates State : { EValidationStates::Failed, EValidationStates::Timeout })
	{
		const FValidatorTally Tally = TallyValidator(State, false, false, Id, Name, NoneListed);
		CHECK_EQUALS(TEXT("It is an optional failure"), Tally.bOptionalFailed, true);
		CHECK_EQUALS(TEXT("It is not a required failure"), Tally.bRequiredFailed, false);
		CHECK_EQUALS(TEXT("An optional one is not counted as required-not-passed"), Tally.bRequiredNotPassed, false);
		CHECK_EQUALS(TEXT("It blocks the submit"), Tally.bSubmitBlocker, true);
		CHECK_EQUALS(TEXT("Its label is FAIL"), LabelIs(Tally.Label, TEXT("FAIL")), true);
	}
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::SubmitDecisionBlocksWithoutFailing", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const FValidatorTally Tally = TallyValidator(EValidationStates::Not_Run, true, true, Id, Name, NoneListed);
	CHECK_EQUALS(TEXT("It is not failed"), Tally.IsFailed(), false);
	CHECK_EQUALS(TEXT("A required one left Not_Run is counted as required-not-passed"), Tally.bRequiredNotPassed, true);
	CHECK_EQUALS(TEXT("It blocks the submit"), Tally.bSubmitBlocker, true);
	CHECK_EQUALS(TEXT("Its label is ----"), LabelIs(Tally.Label, TEXT("----")), true);
}

GROUP_TEST_CASE("ValidatorTallyTest", "SubmitTool::Logic::Validators::TallyValidator::ValidPasses", "[SubmitTool][Logic][Validators][ValidatorTally]")
{
	using namespace ValidatorTallyTestConstants;
	const FValidatorTally Tally = TallyValidator(EValidationStates::Valid, true, false, Id, Name, NoneListed);
	CHECK_EQUALS(TEXT("It is not failed"), Tally.IsFailed(), false);
	CHECK_EQUALS(TEXT("Not counted as required-not-passed"), Tally.bRequiredNotPassed, false);
	CHECK_EQUALS(TEXT("It does not block the submit"), Tally.bSubmitBlocker, false);
	CHECK_EQUALS(TEXT("Its label is PASS"), LabelIs(Tally.Label, TEXT("PASS")), true);
}

#endif
