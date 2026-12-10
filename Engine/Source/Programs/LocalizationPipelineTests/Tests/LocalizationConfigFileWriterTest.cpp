// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationConfigFileWriter.h"

#include "LocalizationPipelineTestUtil.h"
#include "Misc/FileHelper.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

TEST_CASE("System::Localization::Pipeline::ConfigFile::Write", "[LocalizationPipeline]")
{
	SECTION("Sections and lines are written in the order they were added, with a blank line after each section")
	{
		FLocalizationConfigFile ConfigFile(TEXT("Test.ini"));

		FConfigFileSection& CommonSettings = ConfigFile.FindOrAddSection(TEXT("CommonSettings"));
		CommonSettings.AddValue(TEXT("ManifestName"), FString(TEXT("Test.manifest")));
		CommonSettings.AddValue(TEXT("bSkipSourceCheck"), false);

		FConfigFileSection& Step = ConfigFile.FindOrAddSection(TEXT("GatherTextStep0"));
		Step.AddValue(TEXT("CommandletClass"), FString(TEXT("InternationalizationExport")));

		FScopedTestDirectory TestDirectory;
		const FString FilePath = TestDirectory.GetPath() / TEXT("Test.ini");
		REQUIRE(ConfigFile.Write(FilePath));

		FString Written;
		REQUIRE(FFileHelper::LoadFileToString(Written, *FilePath));

		// The exact text matters: these files are read back by the gather steps and can be checked in, so
		// a formatting difference would show up as a spurious diff on every generated file.
		const FString Expected =
			FString(TEXT("[CommonSettings]")) + LINE_TERMINATOR
			+ TEXT("ManifestName=Test.manifest") + LINE_TERMINATOR
			+ TEXT("bSkipSourceCheck=false") + LINE_TERMINATOR
			+ LINE_TERMINATOR
			+ TEXT("[GatherTextStep0]") + LINE_TERMINATOR
			+ TEXT("CommandletClass=InternationalizationExport") + LINE_TERMINATOR
			+ LINE_TERMINATOR;

		CHECK(Written == Expected);
	}

	SECTION("A key repeated under one section writes one line per value, which is how an array is spelled")
	{
		FLocalizationConfigFile ConfigFile(TEXT("Test.ini"));

		FConfigFileSection& Section = ConfigFile.FindOrAddSection(TEXT("CommonSettings"));
		Section.AddValues(TEXT("CulturesToGenerate"), TArray<FString>{ TEXT("en"), TEXT("fr"), TEXT("de") });

		FScopedTestDirectory TestDirectory;
		const FString FilePath = TestDirectory.GetPath() / TEXT("Test.ini");
		REQUIRE(ConfigFile.Write(FilePath));

		FString Written;
		REQUIRE(FFileHelper::LoadFileToString(Written, *FilePath));

		CHECK(Written.Contains(TEXT("CulturesToGenerate=en")));
		CHECK(Written.Contains(TEXT("CulturesToGenerate=fr")));
		CHECK(Written.Contains(TEXT("CulturesToGenerate=de")));
	}

	SECTION("Backslashes in values become forward slashes, so a generated file does not depend on who generated it")
	{
		FLocalizationConfigFile ConfigFile(TEXT("Test.ini"));
		ConfigFile.FindOrAddSection(TEXT("CommonSettings")).AddValue(TEXT("SourcePath"), FString(TEXT("Plugins\\Foo\\Content\\Localization\\Foo")));

		FScopedTestDirectory TestDirectory;
		const FString FilePath = TestDirectory.GetPath() / TEXT("Test.ini");
		REQUIRE(ConfigFile.Write(FilePath));

		FString Written;
		REQUIRE(FFileHelper::LoadFileToString(Written, *FilePath));

		CHECK(Written.Contains(TEXT("SourcePath=Plugins/Foo/Content/Localization/Foo")));
		CHECK_FALSE(Written.Contains(TEXT("\\")));
	}

	SECTION("An empty key or value writes nothing, since an empty value would read back as a deliberate blank")
	{
		FConfigFileSection Section;
		Section.AddValue(TEXT("Key"), FString());
		Section.AddValue(FString(), FString(TEXT("Value")));
		Section.AddValues(TEXT("Key"), TArray<FString>{ TEXT(""), TEXT("Kept") });

		REQUIRE(Section.Lines.Num() == 1);
		CHECK(Section.Lines[0].Value == TEXT("Kept"));
	}

	SECTION("A bool writes as true or false rather than as 1 or 0")
	{
		FConfigFileSection Section;
		Section.AddValue(TEXT("bTrue"), true);
		Section.AddValue(TEXT("bFalse"), false);

		REQUIRE(Section.Lines.Num() == 2);
		CHECK(Section.Lines[0].Value == TEXT("true"));
		CHECK(Section.Lines[1].Value == TEXT("false"));
	}
}

TEST_CASE("System::Localization::Pipeline::ConfigFile::Load", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	SECTION("A written file reads back with the same sections, keys and values")
	{
		FLocalizationConfigFile Original(TEXT("Test.ini"));
		FConfigFileSection& CommonSettings = Original.FindOrAddSection(TEXT("CommonSettings"));
		CommonSettings.AddValue(TEXT("ManifestName"), FString(TEXT("Test.manifest")));
		CommonSettings.AddValues(TEXT("CulturesToGenerate"), TArray<FString>{ TEXT("en"), TEXT("fr") });
		Original.FindOrAddSection(TEXT("GatherTextStep0")).AddValue(TEXT("CommandletClass"), FString(TEXT("GatherTextFromSource")));

		const FString FilePath = TestDirectory.GetPath() / TEXT("RoundTrip.ini");
		REQUIRE(Original.Write(FilePath));

		FLocalizationConfigFile Loaded;
		REQUIRE(Loaded.Load(FilePath));

		REQUIRE(Loaded.GetSections().Num() == 2);
		CHECK(Loaded.GetSections()[0].Name == TEXT("CommonSettings"));
		REQUIRE(Loaded.GetSections()[0].Lines.Num() == 3);
		CHECK(Loaded.GetSections()[0].Lines[0].Key == TEXT("ManifestName"));
		CHECK(Loaded.GetSections()[0].Lines[0].Value == TEXT("Test.manifest"));
		CHECK(Loaded.GetSections()[0].Lines[1].Value == TEXT("en"));
		CHECK(Loaded.GetSections()[0].Lines[2].Value == TEXT("fr"));
		CHECK(Loaded.GetSections()[1].Name == TEXT("GatherTextStep0"));
	}

	SECTION("Comments and blank lines are dropped, and the action prefixes are recognised")
	{
		const FString FilePath = TestDirectory.GetPath() / TEXT("Actions.ini");
		REQUIRE(WriteTestFile(FilePath,
			TEXT("; a comment\n")
			TEXT("// another comment\n")
			TEXT("\n")
			TEXT("[CommonSettings]\n")
			TEXT("Plain=1\n")
			TEXT("+Added=2\n")
			TEXT("!Removed=3\n")
			TEXT("-RemovedValue=4\n")));

		FLocalizationConfigFile Loaded;
		REQUIRE(Loaded.Load(FilePath));

		REQUIRE(Loaded.GetSections().Num() == 1);
		const TArray<FConfigFileLine>& Lines = Loaded.GetSections()[0].Lines;
		REQUIRE(Lines.Num() == 4);
		CHECK(Lines[0].Action == EConfigLineAction::Set);
		CHECK(Lines[0].Key == TEXT("Plain"));
		CHECK(Lines[1].Action == EConfigLineAction::Add);
		CHECK(Lines[1].Key == TEXT("Added"));
		CHECK(Lines[2].Action == EConfigLineAction::RemoveKey);
		CHECK(Lines[2].Key == TEXT("Removed"));
		CHECK(Lines[3].Action == EConfigLineAction::RemoveKeyValue);
		CHECK(Lines[3].Key == TEXT("RemovedValue"));
	}

	SECTION("A key/value line before any section header is dropped, having nothing to belong to")
	{
		const FString FilePath = TestDirectory.GetPath() / TEXT("Orphan.ini");
		REQUIRE(WriteTestFile(FilePath,
			TEXT("Orphan=1\n")
			TEXT("[CommonSettings]\n")
			TEXT("Kept=2\n")));

		FLocalizationConfigFile Loaded;
		REQUIRE(Loaded.Load(FilePath));

		REQUIRE(Loaded.GetSections().Num() == 1);
		REQUIRE(Loaded.GetSections()[0].Lines.Num() == 1);
		CHECK(Loaded.GetSections()[0].Lines[0].Key == TEXT("Kept"));
	}

	SECTION("Quotes around a value are dropped, as UAT drops them when it copies a template")
	{
		const FString FilePath = TestDirectory.GetPath() / TEXT("Quoted.ini");
		REQUIRE(WriteTestFile(FilePath,
			TEXT("[CommonSettings]\n")
			TEXT("Quoted=\"Some value\"\n")
			TEXT("Inner=a\"b\"c\n")));

		FLocalizationConfigFile Loaded;
		REQUIRE(Loaded.Load(FilePath));

		const TArray<FConfigFileLine>& Lines = Loaded.GetSections()[0].Lines;
		REQUIRE(Lines.Num() == 2);
		CHECK(Lines[0].Value == TEXT("Some value"));
		CHECK(Lines[1].Value == TEXT("a\"b\"c"));
	}

	SECTION("A key removed without a value is kept, and a line ending in a backslash continues on the next, without it")
	{
		const FString FilePath = TestDirectory.GetPath() / TEXT("RemoveAndContinue.ini");
		REQUIRE(WriteTestFile(FilePath,
			TEXT("[CommonSettings]\n")
			TEXT("!Removed\n")
			TEXT("Joined=first\\\n")
			TEXT("second\n")));

		FLocalizationConfigFile Loaded;
		REQUIRE(Loaded.Load(FilePath));

		const TArray<FConfigFileLine>& Lines = Loaded.GetSections()[0].Lines;
		REQUIRE(Lines.Num() == 2);
		CHECK(Lines[0].Action == EConfigLineAction::RemoveKey);
		CHECK(Lines[0].Key == TEXT("Removed"));
		CHECK(Lines[1].Key == TEXT("Joined"));
		CHECK(Lines[1].Value == TEXT("firstsecond"));
	}

	SECTION("A section header that does not close opens nothing, and a line with no key is dropped")
	{
		const FString FilePath = TestDirectory.GetPath() / TEXT("Malformed.ini");
		REQUIRE(WriteTestFile(FilePath,
			TEXT("[CommonSettings]\n")
			TEXT("Kept=1\n")
			TEXT("[Broken] ; a comment\n")
			TEXT("Dropped=2\n")
			TEXT("[Other]\n")
			TEXT("=NoKey\n")
			TEXT("AlsoKept=3\n")));

		FLocalizationConfigFile Loaded;
		REQUIRE(Loaded.Load(FilePath));

		REQUIRE(Loaded.GetSections().Num() == 2);
		REQUIRE(Loaded.GetSections()[0].Lines.Num() == 1);
		CHECK(Loaded.GetSections()[0].Lines[0].Key == TEXT("Kept"));
		CHECK(Loaded.GetSections()[1].Name == TEXT("Other"));
		REQUIRE(Loaded.GetSections()[1].Lines.Num() == 1);
		CHECK(Loaded.GetSections()[1].Lines[0].Key == TEXT("AlsoKept"));
	}

	SECTION("A file is written as UTF-8 without a byte order mark, as UAT writes it")
	{
		FLocalizationConfigFile Original(TEXT("Utf8.ini"));
		Original.FindOrAddSection(TEXT("CommonSettings")).AddValue(TEXT("NativeCulture"), FString(TEXT("caf\u00E9")));

		const FString FilePath = TestDirectory.GetPath() / TEXT("Utf8.ini");
		REQUIRE(Original.Write(FilePath));

		TArray<uint8> Bytes;
		REQUIRE(FFileHelper::LoadFileToArray(Bytes, *FilePath));
		REQUIRE(Bytes.Num() > 3);
		CHECK_FALSE((Bytes[0] == 0xEF && Bytes[1] == 0xBB && Bytes[2] == 0xBF));
		CHECK_FALSE((Bytes[0] == 0xFF && Bytes[1] == 0xFE));
		CHECK(Bytes[0] == '[');
	}

	SECTION("Loading a file that is not there fails rather than yielding an empty file")
	{
		FLocalizationConfigFile Loaded;
		CHECK_FALSE(Loaded.Load(TestDirectory.GetPath() / TEXT("DoesNotExist.ini")));
	}
}

TEST_CASE("System::Localization::Pipeline::ConfigFile::ReplacePlaceholders", "[LocalizationPipeline]")
{
	FLocalizationConfigFile Template(TEXT("Template_Import.ini"));
	FConfigFileSection& Section = Template.FindOrAddSection(TEXT("CommonSettings"));
	Section.AddValue(TEXT("SourcePath"), FString(TEXT("%LOCTARGETROOT%/Content/Localization/%LOCTARGETNAME%")));
	Section.AddValue(TEXT("ManifestName"), FString(TEXT("%LOCTARGETNAME%.manifest")));
	Section.AddValue(TEXT("Untouched"), FString(TEXT("NoPlaceholdersHere")));

	const TMap<FString, FString> Replacements = {
		{ TEXT("%LOCTARGETNAME%"), TEXT("MyPlugin") },
		{ TEXT("%LOCTARGETROOT%"), TEXT("Plugins/MyPlugin") },
	};

	const FLocalizationConfigFile Generated = Template.ReplacePlaceholders(Replacements);

	SECTION("Every occurrence of a placeholder in a value is replaced")
	{
		REQUIRE(Generated.GetSections().Num() == 1);
		const TArray<FConfigFileLine>& Lines = Generated.GetSections()[0].Lines;
		REQUIRE(Lines.Num() == 3);
		CHECK(Lines[0].Value == TEXT("Plugins/MyPlugin/Content/Localization/MyPlugin"));
		CHECK(Lines[1].Value == TEXT("MyPlugin.manifest"));
		CHECK(Lines[2].Value == TEXT("NoPlaceholdersHere"));
	}

	SECTION("The template is left alone, so it can generate for more than one target")
	{
		CHECK(Template.GetSections()[0].Lines[0].Value == TEXT("%LOCTARGETROOT%/Content/Localization/%LOCTARGETNAME%"));
	}
}

}
