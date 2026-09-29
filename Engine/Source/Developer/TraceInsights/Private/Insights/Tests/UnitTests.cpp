// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Insights/Tests/InsightsTestUtils.h"
#include "Insights/TimingProfiler/ViewModels/VerseTimerName.h"

namespace UE::Insights::Automation
{

FString GetTraceInsightsUnitTestBaseName()
{
	return FString(TestNames::UnitTests) + TEXT("TraceInsights.");
}

//This test is a stub for Unreal Insights Automation Unit Tests.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceInsightsUnitTest, GetTraceInsightsUnitTestBaseName() + TEXT("Example"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FTraceInsightsUnitTest::RunTest(const FString& Parameters)
{
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTimerNameTest, GetTraceInsightsUnitTestBaseName() + TEXT("VerseTimerName"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FVerseTimerNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::TimingProfiler;

	auto Describe = [](FStringView Name) { return FString::Printf(TEXT("\"%.*s\""), Name.Len(), Name.GetData()); };

	auto TestSplits = [this, &Describe](FStringView QualifiedName, FStringView ExpectedScopePath, FStringView ExpectedFunction, FStringView ExpectedShortName)
	{
		const FString Description = Describe(QualifiedName);

		FVerseNameParts Parts;
		if (!TestTrue(Description + TEXT(" is a qualified Verse name"), SplitQualifiedVerseName(QualifiedName, Parts)))
		{
			return;
		}
		TestEqual(Description + TEXT(" scope path"), FString(Parts.ScopePath), FString(ExpectedScopePath));
		TestEqual(Description + TEXT(" function"), FString(Parts.Function), FString(ExpectedFunction));
		TestEqual(Description + TEXT(" short name"), FString(Parts.ShortName), FString(ExpectedShortName));
	};

	auto TestDoesNotSplit = [this, &Describe](FStringView Name)
	{
		const FString Description = Describe(Name);

		FVerseNameParts Parts;
		TestFalse(Description + TEXT(" is not a qualified Verse name"), SplitQualifiedVerseName(Name, Parts));
		TestEqual(Description + TEXT(" is displayed unchanged"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::FunctionOnly)), FString(Name));
	};

	TestSplits(TEXTVIEW("(/Verse.org/Tests/Lib:)f(:int)"), TEXTVIEW("/Verse.org/Tests/Lib"), TEXTVIEW("f"), TEXTVIEW("f(:int)"));
	TestSplits(TEXTVIEW("(/invaliddomain/MyProject/verse_profiler_load_device:)ChurnIntegers(:int)"), TEXTVIEW("/invaliddomain/MyProject/verse_profiler_load_device"), TEXTVIEW("ChurnIntegers"), TEXTVIEW("ChurnIntegers(:int)"));
	TestSplits(TEXTVIEW("(/A:)f(:int,:?int)"), TEXTVIEW("/A"), TEXTVIEW("f"), TEXTVIEW("f(:int,:?int)"));
	TestSplits(TEXTVIEW("(/A:)f"), TEXTVIEW("/A"), TEXTVIEW("f"), TEXTVIEW("f"));

	// A qualified parameter type puts further parentheses after the leading qualifier.
	TestSplits(TEXTVIEW("(/A:)f(:(/B:)t)"), TEXTVIEW("/A"), TEXTVIEW("f"), TEXTVIEW("f(:(/B:)t)"));

	// Undecorated names, which is how <suspends> functions and all non-Verse timers are traced.
	TestDoesNotSplit(TEXTVIEW("OnBegin"));
	TestDoesNotSplit(TEXTVIEW(">bytecode"));
	TestDoesNotSplit(TEXTVIEW("__SpawnReturnImpl__"));
	TestDoesNotSplit(TEXTVIEW("FEngineLoop::Tick"));
	TestDoesNotSplit(TEXTVIEW("f(:int)"));

	TestDoesNotSplit(TEXTVIEW(""));
	TestDoesNotSplit(TEXTVIEW("("));
	TestDoesNotSplit(TEXTVIEW(")"));
	TestDoesNotSplit(TEXTVIEW("()f"));
	TestDoesNotSplit(TEXTVIEW("(:)"));
	TestDoesNotSplit(TEXTVIEW("(:)f"));
	TestDoesNotSplit(TEXTVIEW("(/A)f"));
	TestDoesNotSplit(TEXTVIEW("(/A:)"));

	const FStringView Name = TEXTVIEW("(/A/B:)Func(:int)");
	TestEqual(TEXT("Full keeps the qualifier"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::Full)), FString(Name));
	TestEqual(TEXT("FunctionAndSignature drops the qualifier"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::FunctionAndSignature)), FString(TEXTVIEW("Func(:int)")));
	TestEqual(TEXT("FunctionOnly drops the signature too"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::FunctionOnly)), FString(TEXTVIEW("Func")));

	return true;
}

} //namespace UE::Insights::Automation
