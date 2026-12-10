// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationVendorSmartlingNaming.h"

#include "LocalizationPipelineTestUtil.h"
#include "LocalizationPortableObjectHash.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

TEST_CASE("System::Localization::Pipeline::Smartling::Filename", "[LocalizationPipeline]")
{
	SECTION("A target with no platform and no prefix keeps its own file name")
	{
		CHECK(MakeSmartlingFilename(TEXT("Game.po"), FString(), FString()) == TEXT("Game.po"));
	}

	SECTION("A split platform becomes a suffix before the extension, not after it")
	{
		CHECK(MakeSmartlingFilename(TEXT("Game.po"), TEXT("PS5"), FString()) == TEXT("Game_PS5.po"));
	}

	SECTION("A remote prefix goes at the front, which is what keeps two plugins' targets apart")
	{
		// Without this, PluginA and PluginB both declaring a target called Plugin would be one file at
		// the vendor, and whichever uploaded last would win.
		CHECK(MakeSmartlingFilename(TEXT("Plugin.po"), FString(), TEXT("PluginA")) == TEXT("PluginA_Plugin.po"));
		CHECK(MakeSmartlingFilename(TEXT("Plugin.po"), FString(), TEXT("PluginB")) == TEXT("PluginB_Plugin.po"));
	}

	SECTION("Prefix and platform compose, prefix outermost")
	{
		CHECK(MakeSmartlingFilename(TEXT("Plugin.po"), TEXT("Switch"), TEXT("PluginA")) == TEXT("PluginA_Plugin_Switch.po"));
	}

	SECTION("A name with no extension gains no trailing dot")
	{
		CHECK(MakeSmartlingFilename(TEXT("Game"), TEXT("PS5"), FString()) == TEXT("Game_PS5"));
		CHECK(MakeSmartlingFileUri(TEXT("Game"), TEXT("Main")) == TEXT("Game_Main"));
	}
}

TEST_CASE("System::Localization::Pipeline::Smartling::FileUri", "[LocalizationPipeline]")
{
	SECTION("The branch name becomes a suffix before the extension")
	{
		CHECK(MakeSmartlingFileUri(TEXT("Game.po"), TEXT("Release-1.2")) == TEXT("Game_Release-1.2.po"));
	}

	SECTION("Two branches of the same target are different files at the vendor")
	{
		const FString Main = MakeSmartlingFileUri(TEXT("Game.po"), TEXT("Main"));
		const FString Release = MakeSmartlingFileUri(TEXT("Game.po"), TEXT("Release"));

		CHECK(Main != Release);
	}

	SECTION("Without a branch name every branch shares one file")
	{
		// Allowed, and warned about at construction, because a job that stopped would be worse than one
		// that reads the wrong branch's translations. Pinned here so the behaviour is deliberate.
		CHECK(MakeSmartlingFileUri(TEXT("Game.po"), FString()) == TEXT("Game.po"));
	}

	SECTION("The URI is built from the prefixed, platform-suffixed name")
	{
		const FString Filename = MakeSmartlingFilename(TEXT("Plugin.po"), TEXT("PS5"), TEXT("PluginA"));
		CHECK(MakeSmartlingFileUri(Filename, TEXT("Main")) == TEXT("PluginA_Plugin_PS5_Main.po"));
	}
}

TEST_CASE("System::Localization::Pipeline::Smartling::Locale", "[LocalizationPipeline]")
{
	SECTION("The four codes Smartling spells differently are mapped")
	{
		CHECK(ConvertCultureToSmartlingLocale(TEXT("es")) == TEXT("es-ES"));
		CHECK(ConvertCultureToSmartlingLocale(TEXT("es-419")) == TEXT("es-MX"));
		CHECK(ConvertCultureToSmartlingLocale(TEXT("zh-Hans")) == TEXT("zh-CN"));
		CHECK(ConvertCultureToSmartlingLocale(TEXT("zh-Hant")) == TEXT("zh-TW"));
	}

	SECTION("Every other culture passes through unchanged")
	{
		for (const TCHAR* Culture : { TEXT("en"), TEXT("fr"), TEXT("de"), TEXT("pl"), TEXT("pt-BR"),
				TEXT("it"), TEXT("ru"), TEXT("ko"), TEXT("tr"), TEXT("ar"), TEXT("ja"), TEXT("vi"),
				TEXT("th"), TEXT("id") })
		{
			CHECK(ConvertCultureToSmartlingLocale(Culture) == Culture);
		}
	}

	SECTION("The mapping does not confuse the two Chinese or the two Spanish codes")
	{
		CHECK(ConvertCultureToSmartlingLocale(TEXT("zh-Hans")) != ConvertCultureToSmartlingLocale(TEXT("zh-Hant")));
		CHECK(ConvertCultureToSmartlingLocale(TEXT("es")) != ConvertCultureToSmartlingLocale(TEXT("es-419")));
	}
}

TEST_CASE("System::Localization::Pipeline::PortableObject::HasSourceStrings", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	const TCHAR* Header =
		TEXT("msgid \"\"\n")
		TEXT("msgstr \"\"\n")
		TEXT("\"POT-Creation-Date: 2026-01-01 00:00\\n\"\n")
		TEXT("\n");

	SECTION("A header-only file has nothing to translate")
	{
		// Every .po file's header contains one msgid, so counting them is the only way to tell an empty
		// file from one with content. Uploading one of these creates a file that can never translate.
		const FString FilePath = TestDirectory.GetPath() / TEXT("Empty.po");
		REQUIRE(WriteTestFile(FilePath, Header));

		CHECK_FALSE(PortableObjectHasSourceStrings(FilePath));
	}

	SECTION("A file with one entry beyond the header has source strings")
	{
		const FString FilePath = TestDirectory.GetPath() / TEXT("OneEntry.po");
		REQUIRE(WriteTestFile(FilePath, FString(Header) + TEXT("msgid \"Hello\"\nmsgstr \"Bonjour\"\n")));

		CHECK(PortableObjectHasSourceStrings(FilePath));
	}

	SECTION("A msgid that is not at the start of its line does not count")
	{
		// Comments reference msgids, and a continuation line can mention one; neither is an entry.
		const FString FilePath = TestDirectory.GetPath() / TEXT("CommentOnly.po");
		REQUIRE(WriteTestFile(FilePath, FString(Header) + TEXT("#. this mentions msgid \"Hello\" in a comment\n")));

		CHECK_FALSE(PortableObjectHasSourceStrings(FilePath));
	}

	SECTION("A file that is not there has nothing to translate rather than failing")
	{
		CHECK_FALSE(PortableObjectHasSourceStrings(TestDirectory.GetPath() / TEXT("Missing.po")));
	}
}

}
