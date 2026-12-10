// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "GenericPlatform/GenericConfigRules.h"

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Tests/TestHarnessAdapter.h"

#if WITH_LOW_LEVEL_TESTS
#include "TestCommon/Expectations.h"
#endif

namespace UE::ConfigRulesTest::Private
{
	using FVars = TMap<FString, FString>;

	// Some tests feed in bad rules on purpose. The parser logs each problem, and the automation framework counts error logs
	// during a test as test failures, so silence the log while parsing.
	struct FScopedQuietConfigRulesLog
	{
		UE_NONCOPYABLE(FScopedQuietConfigRulesLog);

		ELogVerbosity::Type PreviousVerbosity;

		FScopedQuietConfigRulesLog()
			: PreviousVerbosity(LogConfigRules.GetVerbosity())
		{
			LogConfigRules.SetVerbosity(ELogVerbosity::Fatal);
		}

		~FScopedQuietConfigRulesLog()
		{
			LogConfigRules.SetVerbosity(PreviousVerbosity);
		}
	};

	// Rules are written as R"CR(...)CR" literals that start with a newline after the opening delimiter.
	// That newline is dropped so line 1 is the first line of rules.
	// It may be CRLF: compilers differ on whether a raw string keeps the source file's line endings.
	static TConstArrayView<uint8> AsBytes(const ANSICHAR* Rules)
	{
		if (Rules[0] == '\r' && Rules[1] == '\n')
		{
			Rules += 2;
		}
		else if (Rules[0] == '\n')
		{
			++Rules;
		}
		return TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Rules), FCStringAnsi::Strlen(Rules));
	}

	static FVars Parse(const ANSICHAR* Rules, FVars Predefined = FVars())
	{
		FScopedQuietConfigRulesLog QuietLog;
		return FGenericConfigRules::ParseConfigRules(AsBytes(Rules), MoveTemp(Predefined));
	}

	// Returns the value of Key, or "<unset>" so a missing key shows up clearly in a failed comparison.
	static FString Get(const FVars& Vars, const TCHAR* Key)
	{
		const FString* Found = Vars.Find(Key);
		return Found ? *Found : FString(TEXT("<unset>"));
	}

	// Evaluates a single condition list against Predefined and reports whether it held.
	static bool ConditionHolds(const ANSICHAR* ConditionList, FVars Predefined)
	{
		const FString Rules = FString::Printf(TEXT("condition:(%hs),(Result=1)"), ConditionList);
		const FTCHARToUTF8 Utf8(*Rules);
		FScopedQuietConfigRulesLog QuietLog;
		const FVars Result = FGenericConfigRules::ParseConfigRules(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), MoveTemp(Predefined));
		return Result.Contains(TEXT("Result"));
	}

	// The control flow tests use SRC_One=1: a condition on MatchString="1" is true and on MatchString="0" is false.
	static FVars ControlFlowVars()
	{
		return FVars{ { TEXT("SRC_One"), TEXT("1") } };
	}
}

using namespace UE::ConfigRulesTest::Private;

TEST_CASE_NAMED(FConfigRulesPredefinedTest, "System::ApplicationCore::ConfigRules::PredefinedVarsPassThrough", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse("", FVars{ { TEXT("SRC_A"), TEXT("alpha") }, { TEXT("SRC_B"), TEXT("beta") } });
	CHECK_EQUALS(TEXT("Empty rules return only the predefined vars"), Vars.Num(), 2);
	CHECK_EQUALS_SENSITIVE(TEXT("SRC_A is returned unchanged"), Get(Vars, TEXT("SRC_A")), FString(TEXT("alpha")));
	CHECK_EQUALS_SENSITIVE(TEXT("SRC_B is returned unchanged"), Get(Vars, TEXT("SRC_B")), FString(TEXT("beta")));
}

TEST_CASE_NAMED(FConfigRulesCommentsTest, "System::ApplicationCore::ConfigRules::CommentsAndVersion", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse(R"CR(
// version:42
// update the above any time a change is made to this file

; semicolon comment
// set:(CommentedOut=1)
; set:(AlsoCommentedOut=1)

    set:(Indented=1)
)CR");

	CHECK_EQUALS_SENSITIVE(TEXT("'// version:N' sets configRulesVersion"), Get(Vars, TEXT("configRulesVersion")), FString(TEXT("42")));
	CHECK_FALSE_MESSAGE(TEXT("A '//' comment line does not execute"), Vars.Contains(TEXT("CommentedOut")));
	CHECK_FALSE_MESSAGE(TEXT("A ';' comment line does not execute"), Vars.Contains(TEXT("AlsoCommentedOut")));
	CHECK_EQUALS_SENSITIVE(TEXT("Leading whitespace is trimmed"), Get(Vars, TEXT("Indented")), FString(TEXT("1")));
}

TEST_CASE_NAMED(FConfigRulesSetTest, "System::ApplicationCore::ConfigRules::Set", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse(R"CR(
set:(A=1)
set:(B=2, C="three", D="has, a comma", E="has = an equals")
set:(WindowsCompat.r.Some.CVar=0)
set:(Overwritten=old)
set:(Overwritten=new)
set:(SRC_Predefined=replaced)
)CR", FVars{ { TEXT("SRC_Predefined"), TEXT("original") } });

	CHECK_EQUALS_SENSITIVE(TEXT("Single assignment"), Get(Vars, TEXT("A")), FString(TEXT("1")));
	CHECK_EQUALS_SENSITIVE(TEXT("First of several assignments"), Get(Vars, TEXT("B")), FString(TEXT("2")));
	CHECK_EQUALS_SENSITIVE(TEXT("Quoted value has its quotes removed"), Get(Vars, TEXT("C")), FString(TEXT("three")));
	CHECK_EQUALS_SENSITIVE(TEXT("A comma inside quotes does not split the value"), Get(Vars, TEXT("D")), FString(TEXT("has, a comma")));
	CHECK_EQUALS_SENSITIVE(TEXT("An equals sign inside quotes does not split the value"), Get(Vars, TEXT("E")), FString(TEXT("has = an equals")));
	CHECK_EQUALS_SENSITIVE(TEXT("Keys may contain dots"), Get(Vars, TEXT("WindowsCompat.r.Some.CVar")), FString(TEXT("0")));
	CHECK_EQUALS_SENSITIVE(TEXT("A later set overwrites an earlier one"), Get(Vars, TEXT("Overwritten")), FString(TEXT("new")));
	CHECK_EQUALS_SENSITIVE(TEXT("A rule can overwrite a predefined var"), Get(Vars, TEXT("SRC_Predefined")), FString(TEXT("replaced")));
}

TEST_CASE_NAMED(FConfigRulesAppendTest, "System::ApplicationCore::ConfigRules::Append", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse(R"CR(
set:(A=first)
set:(APPEND_A="-second")
set:(APPEND_New=only)
)CR");

	CHECK_EQUALS_SENSITIVE(TEXT("APPEND_ concatenates onto an existing value"), Get(Vars, TEXT("A")), FString(TEXT("first-second")));
	CHECK_EQUALS_SENSITIVE(TEXT("APPEND_ on a missing key behaves like set"), Get(Vars, TEXT("New")), FString(TEXT("only")));
	CHECK_FALSE_MESSAGE(TEXT("The APPEND_ prefix is not stored as part of the key"), Vars.Contains(TEXT("APPEND_A")));
}

TEST_CASE_NAMED(FConfigRulesClearTest, "System::ApplicationCore::ConfigRules::Clear", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse(R"CR(
set:(A=1, B=2, C=3)
clear:(A, B)
clear:(NeverSet)
)CR");

	CHECK_FALSE_MESSAGE(TEXT("A is cleared"), Vars.Contains(TEXT("A")));
	CHECK_FALSE_MESSAGE(TEXT("B is cleared"), Vars.Contains(TEXT("B")));
	CHECK_EQUALS_SENSITIVE(TEXT("C is untouched"), Get(Vars, TEXT("C")), FString(TEXT("3")));
}

TEST_CASE_NAMED(FConfigRulesExpandTest, "System::ApplicationCore::ConfigRules::ExpandVariables", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse(R"CR(
set:(Name=world)
set:(Greeting="hello $(Name)!")
set:(Twice="$(Name)+$(Name)")
set:(FromPredefined="gpu=$(SRC_Gpu)")
set:(Undefined="keep $(NotDefined) as is")
)CR", FVars{ { TEXT("SRC_Gpu"), TEXT("RTX") } });

	CHECK_EQUALS_SENSITIVE(TEXT("$(Var) is replaced by its value"), Get(Vars, TEXT("Greeting")), FString(TEXT("hello world!")));
	CHECK_EQUALS_SENSITIVE(TEXT("Every reference is replaced"), Get(Vars, TEXT("Twice")), FString(TEXT("world+world")));
	CHECK_EQUALS_SENSITIVE(TEXT("Predefined vars can be referenced"), Get(Vars, TEXT("FromPredefined")), FString(TEXT("gpu=RTX")));
	CHECK_EQUALS_SENSITIVE(TEXT("A reference to an undefined var is left verbatim"), Get(Vars, TEXT("Undefined")), FString(TEXT("keep $(NotDefined) as is")));
}

TEST_CASE_NAMED(FConfigRulesConditionCommandTest, "System::ApplicationCore::ConfigRules::ConditionCommand", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars = Parse(R"CR(
set:(ToClear=1, KeepMe=1)
condition:((SourceType=SRC_Vendor,CompareType=CMP_Equal,MatchString="4318")),(Matched=1, Second=2)
condition:((SourceType=SRC_Vendor,CompareType=CMP_Equal,MatchString="32902")),(NotMatched=1)
condition:((SourceType=SRC_Vendor,CompareType=CMP_Equal,MatchString="4318")),(WithClear=1),(ToClear)
condition:((SourceType=SRC_Vendor,CompareType=CMP_Equal,MatchString="32902")),(Unused=1),(KeepMe)
condition:((SourceType=SRC_Vendor,CompareType=CMP_Equal,MatchString="4318"), (SourceType=SRC_Driver,CompareType=CMP_Less,MatchString="500")),(BothTrue=1)
condition:((SourceType=SRC_Vendor,CompareType=CMP_Equal,MatchString="4318"), (SourceType=SRC_Driver,CompareType=CMP_Greater,MatchString="500")),(OneFalse=1)
condition:((SourceType=Matched,CompareType=CMP_Equal,MatchString="1")),(SawEarlierSet=1)
)CR", FVars{ { TEXT("SRC_Vendor"), TEXT("4318") }, { TEXT("SRC_Driver"), TEXT("400") } });

	CHECK_EQUALS_SENSITIVE(TEXT("A true condition runs all of its sets"), Get(Vars, TEXT("Matched")), FString(TEXT("1")));
	CHECK_EQUALS_SENSITIVE(TEXT("A true condition runs its second set"), Get(Vars, TEXT("Second")), FString(TEXT("2")));
	CHECK_FALSE_MESSAGE(TEXT("A false condition runs no sets"), Vars.Contains(TEXT("NotMatched")));
	CHECK_EQUALS_SENSITIVE(TEXT("A true condition with clears runs its sets"), Get(Vars, TEXT("WithClear")), FString(TEXT("1")));
	CHECK_FALSE_MESSAGE(TEXT("A true condition runs its clears"), Vars.Contains(TEXT("ToClear")));
	CHECK_EQUALS_SENSITIVE(TEXT("A false condition runs no clears"), Get(Vars, TEXT("KeepMe")), FString(TEXT("1")));
	CHECK_EQUALS_SENSITIVE(TEXT("Multiple conditions are ANDed (all true)"), Get(Vars, TEXT("BothTrue")), FString(TEXT("1")));
	CHECK_FALSE_MESSAGE(TEXT("Multiple conditions are ANDed (one false)"), Vars.Contains(TEXT("OneFalse")));
	CHECK_EQUALS_SENSITIVE(TEXT("Conditions can test vars set by earlier rules"), Get(Vars, TEXT("SawEarlierSet")), FString(TEXT("1")));
}

TEST_CASE_NAMED(FConfigRulesStringCompareTest, "System::ApplicationCore::ConfigRules::StringComparisons", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars{ { TEXT("SRC_Make"), TEXT("Samsung") } };

	CHECK_MESSAGE(TEXT("CMP_Equal matches an identical string"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_Equal,MatchString="Samsung"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_Equal is case sensitive"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_Equal,MatchString="samsung"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_NotEqual holds for a different string"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_NotEqual,MatchString="Google"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_NotEqual fails for an identical string"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_NotEqual,MatchString="Samsung"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_EqualIgnore ignores case"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_EqualIgnore,MatchString="SAMSUNG"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_NotEqualIgnore ignores case"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_NotEqualIgnore,MatchString="samsung"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_NotEqualIgnore holds for a different string"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_NotEqualIgnore,MatchString="google"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_Less orders non-numeric strings"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_Less,MatchString="Sony"))CR", Vars));
	// Case-sensitively "Samsung" > "SONY" ('a' > 'O'), so only an ignore-case comparison makes this hold
	CHECK_MESSAGE(TEXT("CMP_LessIgnore orders non-numeric strings ignoring case"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_LessIgnore,MatchString="SONY"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_Less is case sensitive"), ConditionHolds(R"CR((SourceType=SRC_Make,CompareType=CMP_Less,MatchString="SONY"))CR", Vars));
}

TEST_CASE_NAMED(FConfigRulesNumericCompareTest, "System::ApplicationCore::ConfigRules::NumericComparisons", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars{ { TEXT("SRC_Num"), TEXT("10") }, { TEXT("SRC_Mem"), TEXT("7.5") } };

	CHECK_MESSAGE(TEXT("CMP_Less holds when less"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_Less,MatchString="11"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_Less fails when equal"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_Less,MatchString="10"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_LessEqual holds when equal"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_LessEqual,MatchString="10"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_LessEqual fails when greater"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_LessEqual,MatchString="9"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_Greater holds when greater"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_Greater,MatchString="9"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_Greater fails when equal"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_Greater,MatchString="10"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_GreaterEqual holds when equal"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_GreaterEqual,MatchString="10"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_GreaterEqual fails when less"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_GreaterEqual,MatchString="11"))CR", Vars));

	// As strings, "10" < "9". Numeric comparison must win when both sides parse.
	CHECK_FALSE_MESSAGE(TEXT("Numbers compare numerically, not as strings"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_Less,MatchString="9"))CR", Vars));
	// As strings, "7.5" > "10", so this only holds as a numeric comparison
	CHECK_MESSAGE(TEXT("Fractional values compare numerically"), ConditionHolds(R"CR((SourceType=SRC_Mem,CompareType=CMP_Less,MatchString="10"))CR", Vars));
	// Truncated to integers, 7.5 and 7.2 are equal, so this only holds if the fraction is kept
	CHECK_MESSAGE(TEXT("The fractional part is compared"), ConditionHolds(R"CR((SourceType=SRC_Mem,CompareType=CMP_Greater,MatchString="7.2"))CR", Vars));
}

TEST_CASE_NAMED(FConfigRulesExistTest, "System::ApplicationCore::ConfigRules::Exist", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars{ { TEXT("SRC_Present"), TEXT("x") } };

	CHECK_MESSAGE(TEXT("[EXIST] + CMP_Exist holds for a defined var"), ConditionHolds(R"CR((SourceType=[EXIST],CompareType=CMP_Exist,MatchString="SRC_Present"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("[EXIST] + CMP_Exist fails for an undefined var"), ConditionHolds(R"CR((SourceType=[EXIST],CompareType=CMP_Exist,MatchString="SRC_Missing"))CR", Vars));
	CHECK_MESSAGE(TEXT("[EXIST] + CMP_NotExist holds for an undefined var"), ConditionHolds(R"CR((SourceType=[EXIST],CompareType=CMP_NotExist,MatchString="SRC_Missing"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("[EXIST] + CMP_NotExist fails for a defined var"), ConditionHolds(R"CR((SourceType=[EXIST],CompareType=CMP_NotExist,MatchString="SRC_Present"))CR", Vars));
}

TEST_CASE_NAMED(FConfigRulesFailClosedTest, "System::ApplicationCore::ConfigRules::UnknownInputsFailClosed", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars{ { TEXT("SRC_Num"), TEXT("10") } };

	CHECK_FALSE_MESSAGE(TEXT("A condition on an undefined SourceType is false"), ConditionHolds(R"CR((SourceType=SRC_NotDefined,CompareType=CMP_NotEqual,MatchString="anything"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("An unknown CompareType is false"), ConditionHolds(R"CR((SourceType=SRC_Num,CompareType=CMP_Bogus,MatchString="10"))CR", Vars));
}

// Without ICU, FRegexMatcher is a stub that never matches
#if UE_ENABLE_ICU
TEST_CASE_NAMED(FConfigRulesRegexTest, "System::ApplicationCore::ConfigRules::Regex", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars{ { TEXT("SRC_Gpu"), TEXT("NVIDIA GeForce RTX 4090") }, { TEXT("SRC_DeviceId"), TEXT("3891") } };

	CHECK_MESSAGE(TEXT("CMP_Regex holds on a match"), ConditionHolds(R"CR((SourceType=SRC_Gpu,CompareType=CMP_Regex,MatchString="^NVIDIA"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("CMP_Regex fails without a match"), ConditionHolds(R"CR((SourceType=SRC_Gpu,CompareType=CMP_Regex,MatchString="^AMD"))CR", Vars));
	CHECK_MESSAGE(TEXT("CMP_Regex supports alternation lists like the Intel device ID rules"), ConditionHolds(R"CR((SourceType=SRC_DeviceId,CompareType=CMP_Regex,MatchString="^(3888|3889|3890|3891)$"))CR", Vars));
	CHECK_FALSE_MESSAGE(TEXT("Anchored alternation does not match a prefix"), ConditionHolds(R"CR((SourceType=SRC_DeviceId,CompareType=CMP_Regex,MatchString="^(389|388)$"))CR", Vars));

	// SRC_PreviousRegexMatch is capture group 1 of the previous regex in the same condition list.
	CHECK_MESSAGE(TEXT("SRC_PreviousRegexMatch exposes capture group 1"),
		ConditionHolds(R"CR((SourceType=SRC_Gpu,CompareType=CMP_Regex,MatchString="RTX (\d+)"),(SourceType=SRC_PreviousRegexMatch,CompareType=CMP_Equal,MatchString="4090"))CR", Vars));
	CHECK_MESSAGE(TEXT("SRC_PreviousRegexMatch can be compared numerically"),
		ConditionHolds(R"CR((SourceType=SRC_Gpu,CompareType=CMP_Regex,MatchString="RTX (\d+)"),(SourceType=SRC_PreviousRegexMatch,CompareType=CMP_GreaterEqual,MatchString="3000"))CR", Vars));
	CHECK_MESSAGE(TEXT("Without a capture group, SRC_PreviousRegexMatch is the whole match"),
		ConditionHolds(R"CR((SourceType=SRC_Gpu,CompareType=CMP_Regex,MatchString="RTX \d+"),(SourceType=SRC_PreviousRegexMatch,CompareType=CMP_Equal,MatchString="RTX 4090"))CR", Vars));
}
#endif // UE_ENABLE_ICU

TEST_CASE_NAMED(FConfigRulesIfElseTest, "System::ApplicationCore::ConfigRules::IfElseIfElse", "[ApplicationContextMask][SmokeFilter]")
{
	// Each branch appends its name to Branch, so a branch that runs by mistake shows up in the value
	{
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
set:(APPEND_Branch=if)
else:
set:(APPEND_Branch=else)
endif:
set:(After=1)
)CR", ControlFlowVars());
		CHECK_EQUALS_SENSITIVE(TEXT("A true if runs its branch"), Get(Vars, TEXT("Branch")), FString(TEXT("if")));
		CHECK_EQUALS_SENSITIVE(TEXT("Lines after endif run"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
	{
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
set:(APPEND_Branch=if)
else:
set:(APPEND_Branch=else)
endif:
set:(After=1)
)CR", ControlFlowVars());
		CHECK_EQUALS_SENSITIVE(TEXT("A false if runs the else branch"), Get(Vars, TEXT("Branch")), FString(TEXT("else")));
		CHECK_EQUALS_SENSITIVE(TEXT("Lines after endif run after an else"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
	{
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
set:(APPEND_Branch=if)
endif:
set:(After=1)
)CR", ControlFlowVars());
		CHECK_FALSE_MESSAGE(TEXT("A false if without else runs nothing"), Vars.Contains(TEXT("Branch")));
		CHECK_EQUALS_SENSITIVE(TEXT("Lines after a skipped if run"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
	{
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
set:(APPEND_Branch=a)
elseif:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
set:(APPEND_Branch=b)
elseif:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
set:(APPEND_Branch=c)
elseif:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
set:(APPEND_Branch=d)
else:
set:(APPEND_Branch=e)
endif:
)CR", ControlFlowVars());
		CHECK_EQUALS_SENSITIVE(TEXT("Only the first true elseif runs"), Get(Vars, TEXT("Branch")), FString(TEXT("c")));
	}
	{
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
set:(APPEND_Branch=a)
elseif:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
set:(APPEND_Branch=b)
else:
set:(APPEND_Branch=c)
endif:
)CR", ControlFlowVars());
		CHECK_EQUALS_SENSITIVE(TEXT("A true if skips later elseif and else branches"), Get(Vars, TEXT("Branch")), FString(TEXT("a")));
	}
}

TEST_CASE_NAMED(FConfigRulesNestedIfTest, "System::ApplicationCore::ConfigRules::NestedIf", "[ApplicationContextMask][SmokeFilter]")
{
	{
		// Nested if inside the taken branch is evaluated normally, and the outer else is still skipped.
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
  if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
    set:(InnerIf=1)
  else:
    set:(InnerElse=1)
  endif:
  set:(OuterAfterInner=1)
else:
  set:(OuterElse=1)
endif:
)CR", ControlFlowVars());
		CHECK_FALSE_MESSAGE(TEXT("Inner false if is skipped"), Vars.Contains(TEXT("InnerIf")));
		CHECK_EQUALS_SENSITIVE(TEXT("Inner else runs"), Get(Vars, TEXT("InnerElse")), FString(TEXT("1")));
		CHECK_EQUALS_SENSITIVE(TEXT("Outer branch continues after the inner endif"), Get(Vars, TEXT("OuterAfterInner")), FString(TEXT("1")));
		CHECK_FALSE_MESSAGE(TEXT("Outer else is skipped"), Vars.Contains(TEXT("OuterElse")));
	}
	{
		// While looking for the outer else, a nested if/endif must not end the search early.
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
  if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
    set:(InnerIf=1)
  else:
    set:(InnerElse=1)
  endif:
  set:(OuterIf=1)
else:
  set:(OuterElse=1)
endif:
set:(After=1)
)CR", ControlFlowVars());
		CHECK_FALSE_MESSAGE(TEXT("Inner if in a skipped branch does not run"), Vars.Contains(TEXT("InnerIf")));
		CHECK_FALSE_MESSAGE(TEXT("Inner else in a skipped branch does not run"), Vars.Contains(TEXT("InnerElse")));
		CHECK_FALSE_MESSAGE(TEXT("Rest of the skipped branch does not run"), Vars.Contains(TEXT("OuterIf")));
		CHECK_EQUALS_SENSITIVE(TEXT("Outer else runs"), Get(Vars, TEXT("OuterElse")), FString(TEXT("1")));
		CHECK_EQUALS_SENSITIVE(TEXT("Lines after the outer endif run"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
	{
		// After a taken branch, a nested if/endif in the skipped else must not end the skip early.
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
  set:(OuterIf=1)
else:
  if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="1"))
    set:(InnerIf=1)
  endif:
  set:(OuterElse=1)
endif:
set:(After=1)
)CR", ControlFlowVars());
		CHECK_EQUALS_SENSITIVE(TEXT("Outer if runs"), Get(Vars, TEXT("OuterIf")), FString(TEXT("1")));
		CHECK_FALSE_MESSAGE(TEXT("Inner if in the skipped else does not run"), Vars.Contains(TEXT("InnerIf")));
		CHECK_FALSE_MESSAGE(TEXT("Rest of the skipped else does not run"), Vars.Contains(TEXT("OuterElse")));
		CHECK_EQUALS_SENSITIVE(TEXT("Lines after the outer endif run"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
}

TEST_CASE_NAMED(FConfigRulesSpecialVarsTest, "System::ApplicationCore::ConfigRules::SpecialVars", "[ApplicationContextMask][SmokeFilter]")
{
	{
		const FVars Vars = Parse(R"CR(
set:(log="hello from a test")
set:(dumpvars=1)
set:(After=1)
)CR");
		CHECK_FALSE_MESSAGE(TEXT("log is consumed and removed"), Vars.Contains(TEXT("log")));
		CHECK_FALSE_MESSAGE(TEXT("dumpvars is consumed and removed"), Vars.Contains(TEXT("dumpvars")));
		CHECK_EQUALS_SENSITIVE(TEXT("Parsing continues after log and dumpvars"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
	{
		const FVars Vars = Parse(R"CR(
set:(Before=1)
set:(break=1)
set:(After=1)
)CR");
		CHECK_EQUALS_SENSITIVE(TEXT("Lines before break run"), Get(Vars, TEXT("Before")), FString(TEXT("1")));
		CHECK_EQUALS_SENSITIVE(TEXT("break stays in the vars"), Get(Vars, TEXT("break")), FString(TEXT("1")));
		CHECK_FALSE_MESSAGE(TEXT("break stops the parse"), Vars.Contains(TEXT("After")));
	}
	{
		const FVars Vars = Parse(R"CR(
set:(Before=1)
set:(error="something went wrong")
set:(After=1)
)CR");
		CHECK_EQUALS_SENSITIVE(TEXT("Lines before error run"), Get(Vars, TEXT("Before")), FString(TEXT("1")));
		CHECK_EQUALS_SENSITIVE(TEXT("error stays in the vars"), Get(Vars, TEXT("error")), FString(TEXT("something went wrong")));
		CHECK_FALSE_MESSAGE(TEXT("error stops the parse"), Vars.Contains(TEXT("After")));
	}
	{
		const FVars Vars = Parse(R"CR(
if:((SourceType=SRC_One,CompareType=CMP_Equal,MatchString="0"))
set:(break=1)
endif:
set:(After=1)
)CR", ControlFlowVars());
		CHECK_EQUALS_SENSITIVE(TEXT("break in a skipped branch has no effect"), Get(Vars, TEXT("After")), FString(TEXT("1")));
	}
}

TEST_CASE_NAMED(FConfigRulesLineEndingsTest, "System::ApplicationCore::ConfigRules::LineEndings", "[ApplicationContextMask][SmokeFilter]")
{
	// CRLF line endings can't be written in a raw string literal, so these rules use escaped literals.
	const FVars Vars = Parse("// version:7\r\nset:(A=1)\r\nset:(B=2)\r\n");
	CHECK_EQUALS_SENSITIVE(TEXT("CRLF: version is read"), Get(Vars, TEXT("configRulesVersion")), FString(TEXT("7")));
	CHECK_EQUALS_SENSITIVE(TEXT("CRLF: first line runs"), Get(Vars, TEXT("A")), FString(TEXT("1")));
	CHECK_EQUALS_SENSITIVE(TEXT("CRLF: second line runs"), Get(Vars, TEXT("B")), FString(TEXT("2")));
}

TEST_CASE_NAMED(FConfigRulesCohortsTest, "System::ApplicationCore::ConfigRules::Cohorts", "[ApplicationContextMask][SmokeFilter]")
{
	const FVars Vars{
		{ TEXT("ABCohort_zeta"), TEXT("control") },
		{ TEXT("ABCohort_alpha"), TEXT("test") },
		{ TEXT("SRC_ABBucket_alpha"), TEXT("42") },
		{ TEXT("WindowsCompat.r.Some.CVar"), TEXT("1") },
	};

	TArray<FConfigRulesCohort> Cohorts = FGenericConfigRules::GetCohorts(Vars);
	Cohorts.Sort();
	CHECK_EQUALS(TEXT("Only ABCohort_ variables are cohorts"), Cohorts.Num(), 2);
	if (Cohorts.Num() == 2)
	{
		CHECK_EQUALS_SENSITIVE(TEXT("Experiment name drops the prefix"), Cohorts[0].Experiment, FString(TEXT("alpha")));
		CHECK_EQUALS_SENSITIVE(TEXT("Group is the variable's value"), Cohorts[0].Group, FString(TEXT("test")));
		CHECK_EQUALS_SENSITIVE(TEXT("Second experiment"), Cohorts[1].Experiment, FString(TEXT("zeta")));
	}

	CHECK_EQUALS_SENSITIVE(TEXT("FormatCohorts sorts and joins"), FGenericConfigRules::FormatCohorts(Vars), FString(TEXT("alpha=test;zeta=control")));
	CHECK_EQUALS_SENSITIVE(TEXT("No cohorts formats as empty"), FGenericConfigRules::FormatCohorts(FVars()), FString());

	const FVars Delimiters{
		{ TEXT("ABCohort_a"), TEXT("test;b=control") },
		{ TEXT("ABCohort_c=d"), TEXT("test") },
		{ TEXT("ABCohort_e"), TEXT("control") },
		{ TEXT("ABCohort_"), TEXT("test") },
		{ TEXT("ABCohort_f"), TEXT("te\x01st") },
	};
	CHECK_EQUALS_SENSITIVE(TEXT("Cohorts with an empty name, ';', '=' or a control character are skipped"), FGenericConfigRules::FormatCohorts(Delimiters), FString(TEXT("e=control")));

	bool bTruncated = true;
	CHECK_EQUALS_SENSITIVE(TEXT("Exactly MaxLen keeps every cohort"), FGenericConfigRules::FormatCohorts(Vars, 23, bTruncated), FString(TEXT("alpha=test;zeta=control")));
	CHECK_FALSE_MESSAGE(TEXT("Exactly MaxLen isn't truncated"), bTruncated);
	CHECK_EQUALS_SENSITIVE(TEXT("Below MaxLen drops whole cohorts"), FGenericConfigRules::FormatCohorts(Vars, 22, bTruncated), FString(TEXT("alpha=test")));
	CHECK_MESSAGE(TEXT("Dropping a cohort sets bOutTruncated"), bTruncated);
	CHECK_EQUALS_SENSITIVE(TEXT("No cohort fits"), FGenericConfigRules::FormatCohorts(Vars, 9, bTruncated), FString());
	CHECK_MESSAGE(TEXT("No cohort fitting is truncated"), bTruncated);
}

#endif // WITH_TESTS
