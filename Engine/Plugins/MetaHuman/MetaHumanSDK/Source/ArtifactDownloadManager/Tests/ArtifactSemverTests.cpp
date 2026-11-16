// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactSemver.h"
#include "Misc/AutomationTest.h"

namespace UE::ArtifactDownloadManager::Tests
{
FSemver ParseOrEmpty(FAutomationTestBase& Test, const TCHAR* Text)
{
	FSemver Version;
	Test.TestTrue(*FString::Printf(TEXT("%s parses"), Text), FSemver::Parse(Text, Version));
	return Version;
}

bool RangeTakes(FAutomationTestBase& Test, const TCHAR* RangeText, const TCHAR* VersionText)
{
	FSemverRange Range;
	if (!Test.TestTrue(*FString::Printf(TEXT("%s parses as a range"), RangeText), FSemverRange::Parse(RangeText, Range)))
	{
		return false;
	}
	return Range.IsSatisfiedBy(ParseOrEmpty(Test, VersionText));
}
} // namespace UE::ArtifactDownloadManager::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSemverOrderTest, "ArtifactDownloadManager.Semver.Order", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSemverOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::Tests;

	TestTrue(TEXT("1.10.0 orders above 1.9.0"), ParseOrEmpty(*this, TEXT("1.9.0")) < ParseOrEmpty(*this, TEXT("1.10.0")));
	TestTrue(TEXT("2.0.0 orders above 1.99.99"), ParseOrEmpty(*this, TEXT("1.99.99")) < ParseOrEmpty(*this, TEXT("2.0.0")));
	TestTrue(TEXT("Build metadata is ignored"), ParseOrEmpty(*this, TEXT("1.0.0+a")) == ParseOrEmpty(*this, TEXT("1.0.0+b")));

	// The semver 2.0.0 spec example, lowest first.
	const TCHAR* Ordered[] = { TEXT("1.0.0-alpha"),  TEXT("1.0.0-alpha.1"), TEXT("1.0.0-alpha.beta"), TEXT("1.0.0-beta"),
		                       TEXT("1.0.0-beta.2"), TEXT("1.0.0-beta.11"), TEXT("1.0.0-rc.1"),       TEXT("1.0.0") };
	for (int32 Index = 1; Index < UE_ARRAY_COUNT(Ordered); ++Index)
	{
		TestTrue(
		    *FString::Printf(TEXT("%s orders below %s"), Ordered[Index - 1], Ordered[Index]),
		    ParseOrEmpty(*this, Ordered[Index - 1]) < ParseOrEmpty(*this, Ordered[Index])
		);
	}

	TArray<FSemver> Versions = { ParseOrEmpty(*this, TEXT("1.2.0")), ParseOrEmpty(*this, TEXT("1.10.0")), ParseOrEmpty(*this, TEXT("1.10.0-rc.1")) };
	Versions.Sort();
	TestEqual(TEXT("Sorted lowest"), Versions[0].ToString(), FString(TEXT("1.2.0")));
	TestEqual(TEXT("Sorted middle"), Versions[1].ToString(), FString(TEXT("1.10.0-rc.1")));
	TestEqual(TEXT("Sorted highest"), Versions[2].ToString(), FString(TEXT("1.10.0")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSemverRangeTest, "ArtifactDownloadManager.Semver.Range", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSemverRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::Tests;

	TestTrue(TEXT("^1.0.0 takes 1.2.1"), RangeTakes(*this, TEXT("^1.0.0"), TEXT("1.2.1")));
	TestFalse(TEXT("^1.0.0 does not take 2.0.0"), RangeTakes(*this, TEXT("^1.0.0"), TEXT("2.0.0")));
	TestFalse(TEXT("^1.0.0 does not take 0.9.0"), RangeTakes(*this, TEXT("^1.0.0"), TEXT("0.9.0")));
	TestTrue(TEXT("^0.2.0 takes 0.2.9"), RangeTakes(*this, TEXT("^0.2.0"), TEXT("0.2.9")));
	TestFalse(TEXT("^0.2.0 stops below 0.3.0"), RangeTakes(*this, TEXT("^0.2.0"), TEXT("0.3.0")));
	TestFalse(TEXT("^0.0.3 stops below 0.0.4"), RangeTakes(*this, TEXT("^0.0.3"), TEXT("0.0.4")));
	TestTrue(TEXT("~1.2.0 takes 1.2.5"), RangeTakes(*this, TEXT("~1.2.0"), TEXT("1.2.5")));
	TestFalse(TEXT("~1.2.0 does not take 1.3.0"), RangeTakes(*this, TEXT("~1.2.0"), TEXT("1.3.0")));
	TestTrue(TEXT("Exact takes the same version"), RangeTakes(*this, TEXT("1.2.1"), TEXT("1.2.1")));
	TestFalse(TEXT("Exact does not take another version"), RangeTakes(*this, TEXT("1.2.1"), TEXT("1.2.2")));
	TestTrue(TEXT(">=1.0.0 <2.0.0 takes 1.5.0"), RangeTakes(*this, TEXT(">=1.0.0 <2.0.0"), TEXT("1.5.0")));
	TestTrue(TEXT("Either side of || matches"), RangeTakes(*this, TEXT("^1.0.0 || ^3.0.0"), TEXT("3.1.0")));
	TestFalse(TEXT("Neither side of || matches"), RangeTakes(*this, TEXT("^1.0.0 || ^3.0.0"), TEXT("2.1.0")));
	TestFalse(TEXT("^1.0.0 does not take a pre-release of another release"), RangeTakes(*this, TEXT("^1.0.0"), TEXT("1.3.0-beta")));
	TestTrue(TEXT("^1.2.0-beta takes a later pre-release of 1.2.0"), RangeTakes(*this, TEXT("^1.2.0-beta"), TEXT("1.2.0-beta.2")));
	TestFalse(TEXT("^ stops below pre-releases of the next major"), RangeTakes(*this, TEXT("^1.2.3 >=2.0.0-alpha"), TEXT("2.0.0-beta")));
	TestFalse(TEXT("^0.2.0 stops below pre-releases of 0.3.0"), RangeTakes(*this, TEXT("^0.2.0 >=0.3.0-alpha"), TEXT("0.3.0-beta")));
	TestFalse(TEXT("^0.0.3 stops below pre-releases of 0.0.4"), RangeTakes(*this, TEXT("^0.0.3 >=0.0.4-alpha"), TEXT("0.0.4-beta")));
	TestFalse(TEXT("~ stops below pre-releases of the next minor"), RangeTakes(*this, TEXT("~1.2.0 >=1.3.0-alpha"), TEXT("1.3.0-beta")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSemverRefusedTest, "ArtifactDownloadManager.Semver.Refused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSemverRefusedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;

	const FString TooLong = TEXT("1.0.0-") + FString::ChrN(MaxSemverLength, TEXT('a'));
	const FString LongestAllowed = TEXT("1.0.0-") + FString::ChrN(MaxSemverLength - 6, TEXT('a'));
	const FString OneTooLong = LongestAllowed + TEXT("a");

	const TCHAR* Refused[] = { TEXT("1.2"),
		                       TEXT("abc"),
		                       TEXT(""),
		                       *TooLong,
		                       *OneTooLong,
		                       TEXT("01.2.3"),
		                       TEXT("1.2.3-"),
		                       TEXT("1.2.3-01"),
		                       TEXT("1.2.3+"),
		                       TEXT("1..3"),
		                       TEXT("^1.2"),
		                       TEXT("^ 1.2.3"),
		                       TEXT("1.2.3 ||"),
		                       TEXT(">=1.2.3 <"),
		                       TEXT("1.2.3.4"),
		                       TEXT("1.2.\u0663"),
		                       TEXT("1.2.3-\u00e9"),
		                       TEXT("2147483648.0.0"),
		                       TEXT("^2147483647.0.0"),
		                       TEXT("~1.2147483647.0"),
		                       TEXT("^0.0.2147483647"),
		                       TEXT("^0.2147483647.0"),
		                       TEXT("1.x"),
		                       TEXT("1.2.x"),
		                       TEXT("*"),
		                       TEXT("v1.2.3"),
		                       TEXT("1.0.0 - 2.0.0"),
		                       TEXT("1.2.3 | 1.2.4"),
		                       TEXT("1.2.3\t"),
		                       TEXT("\t1.2.3"),
		                       TEXT("1.2.3\n") };
	for (const TCHAR* Text : Refused)
	{
		FSemver Version;
		TestFalse(*FString::Printf(TEXT("\"%s\" is refused as a version"), Text), FSemver::Parse(Text, Version));
		TestFalse(*FString::Printf(TEXT("\"%s\" is refused as a version or range"), Text), IsValidVersionOrRange(Text));
	}

	const TCHAR* Accepted[] = { TEXT("1.2.1"),   TEXT("^1.0.0"),        TEXT("~0.2.0"), TEXT(">=1.0.0 <2.0.0"), TEXT("1.0.0-rc.1+build.5"),
		                        *LongestAllowed, TEXT("2147483647.0.0") };
	for (const TCHAR* Text : Accepted)
	{
		TestTrue(*FString::Printf(TEXT("\"%s\" is a valid version or range"), Text), IsValidVersionOrRange(Text));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSemverEndSpacesTest, "ArtifactDownloadManager.Semver.EndSpaces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSemverEndSpacesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;

	TestEqual(TEXT("End spaces are trimmed"), FString(TrimVersionSpaces(TEXTVIEW("  ^1.0.0 "))), FString(TEXT("^1.0.0")));
	TestEqual(TEXT("Inner spaces stay"), FString(TrimVersionSpaces(TEXTVIEW(" >=1.0.0 <2.0.0 "))), FString(TEXT(">=1.0.0 <2.0.0")));
	TestEqual(TEXT("A tab is not trimmed"), FString(TrimVersionSpaces(TEXTVIEW("1.2.1\t "))), FString(TEXT("1.2.1\t")));
	TestTrue(TEXT("Only spaces trims to nothing"), TrimVersionSpaces(TEXTVIEW("   ")).IsEmpty());

	TestTrue(TEXT("A version with end spaces is valid"), IsValidVersionOrRange(TEXTVIEW(" 1.2.1 ")));
	TestFalse(TEXT("Only spaces is refused"), IsValidVersionOrRange(TEXTVIEW("   ")));

	// The length limit counts the trimmed text.
	const FString LongestAllowed = TEXT("1.0.0-") + FString::ChrN(MaxSemverLength - 6, TEXT('a'));
	TestTrue(TEXT("End spaces do not count in the length"), IsValidVersionOrRange(TEXT("  ") + LongestAllowed + TEXT("  ")));
	TestFalse(TEXT("One over the limit is refused after trimming"), IsValidVersionOrRange(TEXT(" ") + LongestAllowed + TEXT("a ")));

	FSemver Version;
	TestFalse(TEXT("The version parser does not trim"), FSemver::Parse(TEXTVIEW(" 1.2.1"), Version));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
