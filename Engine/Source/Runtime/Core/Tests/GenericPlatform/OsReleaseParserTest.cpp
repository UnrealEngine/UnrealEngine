// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "GenericPlatform/OsReleaseParser.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Tests/TestHarnessAdapter.h"

TEST_CASE_NAMED(FOsReleaseParserTest, "System::Core::GenericPlatform::OsReleaseParser", "[Core][GenericPlatform][SmokeFilter]")
{
	using UE::Core::Private::ParseOsReleaseLines;

	SECTION("Unquoted values")
	{
		const TArray<FString> Lines = { TEXT("ID=arch"), TEXT("BUILD_ID=rolling") };
		const TMap<FString, FString> Fields = ParseOsReleaseLines(Lines);
		CHECK(Fields.Num() == 2);
		CHECK(Fields.FindRef(TEXT("ID")).Equals(TEXT("arch"), ESearchCase::CaseSensitive));
		CHECK(Fields.FindRef(TEXT("BUILD_ID")).Equals(TEXT("rolling"), ESearchCase::CaseSensitive));
	}

	SECTION("Double-quoted values")
	{
		const TArray<FString> Lines = { TEXT("PRETTY_NAME=\"Fedora Linux 43 (Workstation Edition)\""), TEXT("VARIANT=\"\"") };
		const TMap<FString, FString> Fields = ParseOsReleaseLines(Lines);
		CHECK(Fields.FindRef(TEXT("PRETTY_NAME")).Equals(TEXT("Fedora Linux 43 (Workstation Edition)"), ESearchCase::CaseSensitive));
		REQUIRE(Fields.Contains(TEXT("VARIANT")));
		CHECK(Fields.FindRef(TEXT("VARIANT")).IsEmpty());
	}

	SECTION("Comments, blank lines and lines without = are skipped")
	{
		const TArray<FString> Lines = { TEXT("# Comment"), TEXT(""), TEXT("   "), TEXT("  # Indented comment"), TEXT("NotAField"), TEXT("ID=debian") };
		const TMap<FString, FString> Fields = ParseOsReleaseLines(Lines);
		CHECK(Fields.Num() == 1);
		CHECK(Fields.FindRef(TEXT("ID")).Equals(TEXT("debian"), ESearchCase::CaseSensitive));
	}

	SECTION("Whitespace around keys and values is trimmed")
	{
		const TArray<FString> Lines = { TEXT("  ID = ubuntu  "), TEXT("\tNAME=\"Ubuntu\"\t") };
		const TMap<FString, FString> Fields = ParseOsReleaseLines(Lines);
		CHECK(Fields.FindRef(TEXT("ID")).Equals(TEXT("ubuntu"), ESearchCase::CaseSensitive));
		CHECK(Fields.FindRef(TEXT("NAME")).Equals(TEXT("Ubuntu"), ESearchCase::CaseSensitive));
	}

	SECTION("Only the first = separates key and value")
	{
		const TArray<FString> Lines = { TEXT("HOME_URL=\"https://example.com/?a=b\"") };
		const TMap<FString, FString> Fields = ParseOsReleaseLines(Lines);
		CHECK(Fields.FindRef(TEXT("HOME_URL")).Equals(TEXT("https://example.com/?a=b"), ESearchCase::CaseSensitive));
	}

	SECTION("A repeated key keeps the last value")
	{
		const TArray<FString> Lines = { TEXT("ID=first"), TEXT("ID=second") };
		const TMap<FString, FString> Fields = ParseOsReleaseLines(Lines);
		CHECK(Fields.Num() == 1);
		CHECK(Fields.FindRef(TEXT("ID")).Equals(TEXT("second"), ESearchCase::CaseSensitive));
	}

	SECTION("No lines")
	{
		CHECK(ParseOsReleaseLines(TConstArrayView<FString>()).IsEmpty());
	}
}

#endif // WITH_TESTS
