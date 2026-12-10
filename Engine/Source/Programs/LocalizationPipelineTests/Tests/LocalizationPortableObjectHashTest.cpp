// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationPortableObjectHash.h"

#include "LocalizationPipelineTestUtil.h"
#include "LocalizationProjectInfo.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** A .po file's header, which every export rewrites with the time it ran. */
	const TCHAR* HeaderWithDate =
		TEXT("msgid \"\"\n")
		TEXT("msgstr \"\"\n")
		TEXT("\"POT-Creation-Date: 2026-01-01 00:00\\n\"\n")
		TEXT("\n");

	const TCHAR* HeaderWithLaterDate =
		TEXT("msgid \"\"\n")
		TEXT("msgstr \"\"\n")
		TEXT("\"POT-Creation-Date: 2026-06-15 12:34\\n\"\n")
		TEXT("\n");

	const TCHAR* OneEntry =
		TEXT("#. Key:\tHello\n")
		TEXT("msgid \"Hello\"\n")
		TEXT("msgstr \"Bonjour\"\n");

	const TCHAR* OneChangedEntry =
		TEXT("#. Key:\tHello\n")
		TEXT("msgid \"Hello\"\n")
		TEXT("msgstr \"Salut\"\n");
}

TEST_CASE("System::Localization::Pipeline::PortableObjectHash::Content", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	SECTION("Two files differing only in their header hash the same")
	{
		const FString FileA = TestDirectory.GetPath() / TEXT("A.po");
		const FString FileB = TestDirectory.GetPath() / TEXT("B.po");
		REQUIRE(WriteTestFile(FileA, FString(HeaderWithDate) + OneEntry));
		REQUIRE(WriteTestFile(FileB, FString(HeaderWithLaterDate) + OneEntry));

		// This is the whole point: an export rewrites every file's timestamp, so hashing the header would
		// report every file as changed on every run.
		CHECK(HashPortableObjectFile(FileA) == HashPortableObjectFile(FileB));
	}

	SECTION("A changed translation changes the hash")
	{
		const FString FileA = TestDirectory.GetPath() / TEXT("A.po");
		const FString FileB = TestDirectory.GetPath() / TEXT("B.po");
		REQUIRE(WriteTestFile(FileA, FString(HeaderWithDate) + OneEntry));
		REQUIRE(WriteTestFile(FileB, FString(HeaderWithDate) + OneChangedEntry));

		CHECK_FALSE(HashPortableObjectFile(FileA) == HashPortableObjectFile(FileB));
	}

	SECTION("Line endings do not affect the hash")
	{
		const FString FileLf = TestDirectory.GetPath() / TEXT("Lf.po");
		const FString FileCrLf = TestDirectory.GetPath() / TEXT("CrLf.po");

		const FString Contents = FString(HeaderWithDate) + OneEntry;
		REQUIRE(WriteTestFile(FileLf, Contents));
		REQUIRE(WriteTestFile(FileCrLf, Contents.Replace(TEXT("\n"), TEXT("\r\n"))));

		CHECK(HashPortableObjectFile(FileLf) == HashPortableObjectFile(FileCrLf));
	}

	SECTION("A file that cannot be read hashes invalid, so it is never mistaken for unchanged")
	{
		const FMD5Hash Hash = HashPortableObjectFile(TestDirectory.GetPath() / TEXT("Missing.po"));
		CHECK_FALSE(Hash.IsValid());
	}
}

TEST_CASE("System::Localization::Pipeline::PortableObjectHash::Compare", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	// One batch, laid out the way the pipeline expects: <target dir>/Content/Localization/...
	FLocalizationBatch Batch;
	Batch.LocalizationTargetDirectory = TEXT("MyPlugin");

	const FString LocalizationPath = TestDirectory.GetPath() / TEXT("MyPlugin") / TEXT("Content") / TEXT("Localization") / TEXT("MyTarget");
	const FString FrenchFile = LocalizationPath / TEXT("fr") / TEXT("MyTarget.po");
	const FString GermanFile = LocalizationPath / TEXT("de") / TEXT("MyTarget.po");

	REQUIRE(WriteTestFile(FrenchFile, FString(HeaderWithDate) + OneEntry));
	REQUIRE(WriteTestFile(GermanFile, FString(HeaderWithDate) + OneEntry));

	const FPortableObjectHashes InitialHashes = HashPortableObjectFiles({ Batch }, TestDirectory.GetPath());

	SECTION("Every .po file under the batch is found, however deeply nested")
	{
		CHECK(InitialHashes.Num() == 2);
	}

	SECTION("A file rewritten with only a new timestamp reports as unchanged")
	{
		REQUIRE(WriteTestFile(FrenchFile, FString(HeaderWithLaterDate) + OneEntry));

		const TArray<FPortableObjectChange> Changes = ComparePortableObjectHashes(InitialHashes, HashPortableObjectFiles({ Batch }, TestDirectory.GetPath()));

		REQUIRE(Changes.Num() == 2);
		for (const FPortableObjectChange& Change : Changes)
		{
			CHECK(Change.Change == EPortableObjectChange::Unchanged);
		}
	}

	SECTION("A file with a new translation reports as modified, and a new file as added")
	{
		REQUIRE(WriteTestFile(FrenchFile, FString(HeaderWithDate) + OneChangedEntry));
		REQUIRE(WriteTestFile(LocalizationPath / TEXT("ja") / TEXT("MyTarget.po"), FString(HeaderWithDate) + OneEntry));

		const TArray<FPortableObjectChange> Changes = ComparePortableObjectHashes(InitialHashes, HashPortableObjectFiles({ Batch }, TestDirectory.GetPath()));
		REQUIRE(Changes.Num() == 3);

		int32 NumModified = 0;
		int32 NumAdded = 0;
		int32 NumUnchanged = 0;
		for (const FPortableObjectChange& Change : Changes)
		{
			NumModified += Change.Change == EPortableObjectChange::Modified;
			NumAdded += Change.Change == EPortableObjectChange::Added;
			NumUnchanged += Change.Change == EPortableObjectChange::Unchanged;
		}

		CHECK(NumModified == 1);
		CHECK(NumAdded == 1);
		CHECK(NumUnchanged == 1);
	}

	SECTION("A file a dry run left behind is not one of the project's, so it is never reported as added")
	{
		REQUIRE(WriteTestFile(LocalizationPath / TEXT("fr") / TEXT("MyTarget_dryrun.po"), FString(HeaderWithDate) + OneChangedEntry));

		const FPortableObjectHashes CurrentHashes = HashPortableObjectFiles({ Batch }, TestDirectory.GetPath());
		CHECK(CurrentHashes.Num() == 2);

		for (const FPortableObjectChange& Change : ComparePortableObjectHashes(InitialHashes, CurrentHashes))
		{
			CHECK(Change.Change == EPortableObjectChange::Unchanged);
		}
	}

	SECTION("A batch whose localization directory does not exist contributes nothing")
	{
		FLocalizationBatch AbsentBatch;
		AbsentBatch.LocalizationTargetDirectory = TEXT("NotHere");

		CHECK(HashPortableObjectFiles({ AbsentBatch }, TestDirectory.GetPath()).IsEmpty());
	}
}


TEST_CASE("System::Localization::Pipeline::PortableObjectHash::DownloadContent", "[LocalizationPipeline]")
{
	SECTION("A download differing only in its header's timestamp hashes the same")
	{
		CHECK(HashPortableObjectContent(FString(HeaderWithDate) + OneEntry) == HashPortableObjectContent(FString(HeaderWithLaterDate) + OneEntry));
	}

	SECTION("A changed translation changes the hash")
	{
		CHECK(HashPortableObjectContent(FString(HeaderWithDate) + OneEntry) != HashPortableObjectContent(FString(HeaderWithDate) + OneChangedEntry));
	}

	SECTION("A string wrapped over several lines hashes the same as one written on a single line")
	{
		const FString Unwrapped = FString(HeaderWithDate)
			+ TEXT("msgid \"Hello there\"\n")
			+ TEXT("msgstr \"Bonjour a tous\"\n");
		const FString Wrapped = FString(HeaderWithDate)
			+ TEXT("msgid \"\"\n")
			+ TEXT("\"Hello \"\n")
			+ TEXT("\"there\"\n")
			+ TEXT("msgstr \"Bonjour \"\n")
			+ TEXT("\"a tous\"\n");

		CHECK(HashPortableObjectContent(Unwrapped) == HashPortableObjectContent(Wrapped));
	}

	SECTION("Line endings do not change the hash")
	{
		const FString WithLf = FString(HeaderWithDate) + OneEntry;
		CHECK(HashPortableObjectContent(WithLf) == HashPortableObjectContent(WithLf.Replace(TEXT("\n"), TEXT("\r\n"))));
	}

	SECTION("A first entry with a context is not a header, so its translation still counts")
	{
		const TCHAR* ContextEntry = TEXT("msgctxt \"Menu\"\nmsgid \"\"\nmsgstr \"Bonjour\"\n");
		const TCHAR* ChangedContextEntry = TEXT("msgctxt \"Menu\"\nmsgid \"\"\nmsgstr \"Salut\"\n");

		CHECK(HashPortableObjectContent(ContextEntry) != HashPortableObjectContent(ChangedContextEntry));
	}

	SECTION("A first entry whose empty msgid is continued is not a header, so its translation still counts")
	{
		const TCHAR* ContinuedEntry = TEXT("msgid \"\"\n\"Hello\"\nmsgstr \"Bonjour\"\n\n");
		const TCHAR* ChangedContinuedEntry = TEXT("msgid \"\"\n\"Hello\"\nmsgstr \"Salut\"\n\n");

		CHECK(HashPortableObjectContent(ContinuedEntry) != HashPortableObjectContent(ChangedContinuedEntry));
	}
}

}
