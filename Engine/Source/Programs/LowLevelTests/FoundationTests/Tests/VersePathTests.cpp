// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/VersePath.h"

#include "TestCommon/Expectations.h"
#include "TestHarness.h"

class FVersePathTestsBase
{
public:
	void RunBasicTests();
};

void FVersePathTestsBase::RunBasicTests()
{
	using namespace UE::Core;

	const FUtf8StringView TestPaths[] =
	{
		u8R"(/)",
		u8R"(/user@example.com/A/B/C)",
		u8R"(/user@example.com/A/C)",
		u8R"(/user@example.com/B/C)",
		u8R"(/epiclabs@fortnite.com/A/B)",
		u8R"(/verse.org/operator'+')",
		u8R"(/example/A/(/example/A/B:)C)",
	};
	constexpr unsigned ArraySize = UE_ARRAY_COUNT(TestPaths);

	FStrongVersePath Handles[ArraySize];
	for (unsigned i = 0; i < ArraySize; ++i)
	{
		Handles[i] = FStrongVersePath(TestPaths[i]);
		TestEqualSensitive(TEXT("Test paths should be reconstructible"), Handles[i].ToString(), TestPaths[i]);
	}

	TestTrue(TEXT(R"(Root path "/" should map to GlobalVersePathRootHandle)"), Handles[0] == GlobalVersePathRootHandle);
	TestFalse(TEXT(""), Handles[1].GetParent() == Handles[2]);
	TestTrue(TEXT(""), Handles[1].GetParent().GetParent() == Handles[2].GetParent());

	TestTrue(TEXT(R"(Root path "/" is not a valid reference path)"), !FStrongVersePath(u8R"(/example/(/:)A)"));
	TestTrue(TEXT("Top-level elements can't have reference paths"), !FStrongVersePath(GlobalVersePathRootHandle, Handles[1], u8"A"));
	TestTrue(TEXT(R"(Reference path can't be "/")"), !FStrongVersePath(Handles[1], GlobalVersePathRootHandle, u8"A"));
	TestTrue(TEXT(R"(Top-level identifier can't start with ".")"), !FStrongVersePath(GlobalVersePathRootHandle, InvalidVersePathHandle, u8".com"));
	TestTrue(TEXT(R"(Top-level identifier can't start with ".")"), !FStrongVersePath(u8"/.com"));
	TestTrue(TEXT(R"(Non top-level identifier can't contain ".")"), !FStrongVersePath(Handles[1], InvalidVersePathHandle, u8"verse.org"));
	TestTrue(TEXT(R"(Non top-level identifier can't contain ".")"), !FStrongVersePath(u8"/a/verse.org"));
	TestTrue(TEXT("Top-level path constructor should succeed"), !!FStrongVersePath(GlobalVersePathRootHandle, InvalidVersePathHandle, u8"verse.org"));
	TestTrue(TEXT("Non top-level path constructor should succeed"), !!FStrongVersePath(Handles[1], InvalidVersePathHandle, u8"D"));
	TestTrue(TEXT("Non top-level path constructor with reference path should succeed"), !!FStrongVersePath(Handles[1], Handles[2], u8"D"));
	TestTrue(TEXT("Very deep path constructor should succeed"), !!FStrongVersePath(u8R"(/a/v/e/r/y/d/e/e/p/p/a/t/h)"));
	TestTrue(TEXT("Top-level identifier should be case-insensitive"), FStrongVersePath(u8R"(/VERSE.ORG)") == FStrongVersePath(u8R"(/verse.org)"));
	TestTrue(TEXT("Non top-level path identifier should be case-sensitive"), FStrongVersePath(u8R"(/verse.org/A)") != FStrongVersePath(u8R"(/verse.org/a)"));
}

TEST_CASE("VersePath::Basic", "[VersePath]")
{
	FVersePathTestsBase Tests;
	Tests.RunBasicTests();
}
