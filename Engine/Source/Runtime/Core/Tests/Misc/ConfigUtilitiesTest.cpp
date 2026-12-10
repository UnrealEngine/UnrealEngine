// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigUtilities.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Tests/TestHarnessAdapter.h"

// Android low level tests never set GFilePathBase, which is only assigned from the JNI entry points the
// test runner does not call, so every FPaths location resolves to a read only filesystem root and the
// scratch ini below cannot be written. The cases that need one are compiled out there.
#if !PLATFORM_ANDROID

namespace
{
	// ValidateConfigFileSyntax reads the file back off disk, so the text has to go through one
	TArray<FString> ValidateIniText(const FString& Text)
	{
		const FString TempPath = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("ConfigUtilitiesTest"), TEXT(".ini"));

		// ValidateConfigFileSyntax returns without an error when it cannot read the file, which is the
		// same empty list the positive cases below assert, so a failed write has to fail the test here
		REQUIRE(FFileHelper::SaveStringToFile(Text, *TempPath));

		// Parse it first, the way a caller that is validating a file it just loaded would
		FConfigFile IniFile;
		IniFile.Read(TempPath);

		TArray<FString> Errors;
		UE::ConfigUtilities::ValidateConfigFileSyntax(IniFile, TempPath, Errors);

		IFileManager::Get().Delete(*TempPath);

		// Errors[0] is the summary line the validator prepends when anything was found
		if (Errors.Num() > 0)
		{
			Errors.RemoveAt(0);
		}
		return Errors;
	}
}

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::EscapedQuotesInQuotedValue", "[Config][Smoke]")
{
	// The parser hands back "', for this line: the delimiting quotes are gone and \" is now a lone "
	const TArray<FString> Errors = ValidateIniText(
		TEXT("[/Script/GameplayTags.GameplayTagsSettings]\r\nInvalidTagCharacters=\"\\\"\\',\"\r\n"));

	CHECK(Errors.IsEmpty());
}

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::UnterminatedQuotedValue", "[Config][Smoke]")
{
	const TArray<FString> Errors = ValidateIniText(TEXT("[Section]\r\nKey=\"unterminated\r\n"));

	REQUIRE(Errors.Num() == 1);
	CHECK(Errors[0].Contains(TEXT("Unterminated quoted value")));
	CHECK(Errors[0].Contains(TEXT("Section:Key")));
}

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::UnbalancedQuotesInStructValue", "[Config][Smoke]")
{
	// The value is not quote delimited, so its quotes are the ones in the file and one is missing
	const TArray<FString> Errors = ValidateIniText(TEXT("[Section]\r\nKey=(A=\"x\",B=\"y)\r\n"));

	// Both fire: the quote that is missing also swallows the ')' that would have closed the struct
	REQUIRE(Errors.Num() == 2);
	CHECK(Errors[0].Contains(TEXT("Unbalanced quotes")));
	CHECK(Errors[1].Contains(TEXT("Unclosed opening parenthesis")));
}

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::ExtraClosingParenthesis", "[Config][Smoke]")
{
	const TArray<FString> Errors = ValidateIniText(TEXT("[Section]\r\nKey=(A=1))\r\n"));

	REQUIRE(Errors.Num() == 1);
	CHECK(Errors[0].Contains(TEXT("Extra closing parenthesis")));
}

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::UnclosedParenthesis", "[Config][Smoke]")
{
	const TArray<FString> Errors = ValidateIniText(TEXT("[Section]\r\nKey=(A=1,B=2\r\n"));

	REQUIRE(Errors.Num() == 1);
	CHECK(Errors[0].Contains(TEXT("Unclosed opening parenthesis")));
}

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::ReportsTheLineTheValueStartsOn", "[Config][Smoke]")
{
	const TArray<FString> Errors = ValidateIniText(
		TEXT("[Section]\r\nA=(1)\r\nB=(2)\r\nC=(3)\r\n\r\nD=(4)\r\nLongKeyName=(A=1,B=2\r\n"));

	REQUIRE(Errors.Num() == 1);
	// The line the value starts on, not an offset into the line: the key alone is 12 characters
	CHECK(Errors[0].Contains(TEXT("(7):")));
	CHECK(!Errors[0].Contains(TEXT("(12)")));
}

#endif // !PLATFORM_ANDROID

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::UnreadableFileIsReported", "[Config][Smoke]")
{
	const FString MissingPath = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("ConfigUtilitiesMissing"), TEXT(".ini"));
	REQUIRE(!IFileManager::Get().FileExists(*MissingPath));

	FConfigFile IniFile;
	TArray<FString> Errors;
	UE::ConfigUtilities::ValidateConfigFileSyntax(IniFile, MissingPath, Errors);

	REQUIRE(Errors.Num() == 1);
	CHECK(Errors[0].Contains(TEXT("Could not read the file")));
}

#if !PLATFORM_ANDROID

TEST_CASE("UE::ConfigUtilities::ValidateConfigFileSyntax::AcceptsWhatTheParserAccepts", "[Config][Smoke]")
{
	SECTION("Balanced struct value")
	{
		CHECK(ValidateIniText(TEXT("[Section]\r\nKey=(A=\"x\",B=\"y\")\r\n")).IsEmpty());
	}

	SECTION("Parentheses inside a quoted value")
	{
		CHECK(ValidateIniText(TEXT("[Section]\r\nKey=\"Press ( to open\"\r\n")).IsEmpty());
	}

	SECTION("Value continued across lines inside braces")
	{
		CHECK(ValidateIniText(TEXT("[Section]\r\nKey={\r\nA=\"x\",\r\nB=\"y\"\r\n}\r\n")).IsEmpty());
	}

	SECTION("Value continued across lines after a backslash")
	{
		CHECK(ValidateIniText(TEXT("[Section]\r\nKey=(A=\"x\",\\\r\nB=\"y\")\r\n")).IsEmpty());
	}

	SECTION("Double slash comment is not part of the value")
	{
		CHECK(ValidateIniText(TEXT("[Section]\r\nKey=1 // it's fine\r\n")).IsEmpty());
	}

	SECTION("Semicolon comment line")
	{
		CHECK(ValidateIniText(TEXT("[Section]\r\n; a comment with a lone \" in it\r\n")).IsEmpty());
	}
}

#endif // !PLATFORM_ANDROID

#endif // WITH_LOW_LEVEL_TESTS
