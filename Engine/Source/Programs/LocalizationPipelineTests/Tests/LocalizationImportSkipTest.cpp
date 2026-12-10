// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationImportSkip.h"

#include "LocalizationPipelineTestUtil.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** A version 2 localization info file recording the given steps. */
	FString MakeLocInfo(const FString& Steps)
	{
		return FString::Printf(TEXT("{\"FormatVersion\":2,\"Steps\":{%s}}"), *Steps);
	}

	/** One step's entry, with either revision left out when empty. */
	FString MakeStep(const TCHAR* StepName, const TCHAR* LastSucceeded, const TCHAR* LastChanged)
	{
		TArray<FString> Fields;
		if (*LastSucceeded)
		{
			Fields.Add(FString::Printf(TEXT("\"LastSucceeded\":\"%s\""), LastSucceeded));
		}
		if (*LastChanged)
		{
			Fields.Add(FString::Printf(TEXT("\"LastChanged\":\"%s\""), LastChanged));
		}
		return FString::Printf(TEXT("\"%s\":{%s}"), StepName, *FString::Join(Fields, TEXT(",")));
	}

	/** Whether the rule keeps the import for a target recording the given file. */
	bool KeepsImport(const FScopedTestDirectory& TestDirectory, const FString& LocInfoContents)
	{
		const FString LocInfoPath = TestDirectory.GetPath() / TEXT("Target.locinfo");
		REQUIRE(WriteTestFile(LocInfoPath, LocInfoContents));
		return FindUnimportedDownload(LocInfoPath).IsSet();
	}
}

TEST_CASE("System::Localization::Pipeline::ImportSkip::FindUnimportedDownload", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	SECTION("A target with no localization info file keeps its import")
	{
		CHECK(FindUnimportedDownload(TestDirectory.GetPath() / TEXT("Missing.locinfo")).IsSet());
	}

	SECTION("A version 1 file, which recorded only a gather, keeps the import")
	{
		CHECK(KeepsImport(TestDirectory, TEXT("{\"FormatVersion\":1,\"Revision\":\"100\"}")));
	}

	SECTION("A downloaded change that was never imported keeps the import")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("200"), TEXT("200")))));
	}

	SECTION("An import that last succeeded behind the downloaded change keeps the import")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("200"), TEXT("200")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("150"), TEXT("150")))));
	}

	SECTION("An import that failed after the downloaded change keeps the import")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("200"), TEXT("200")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("150"), TEXT("250")))));
	}

	SECTION("An import that succeeded at the downloaded change may be skipped")
	{
		CHECK_FALSE(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("200"), TEXT("200")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("200"), TEXT("200")))));
	}

	SECTION("An import that succeeded after the downloaded change may be skipped")
	{
		CHECK_FALSE(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("200"), TEXT("200")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("250"), TEXT("250")))));
	}

	SECTION("An unchanged download since the import may be skipped")
	{
		CHECK_FALSE(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("300"), TEXT("200")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("250"), TEXT("250")))));
	}

	SECTION("A partial download that changed something after the import keeps the import")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("100"), TEXT("300")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("250"), TEXT("250")))));
	}

	SECTION("An import that failed after its last success keeps the import, however old the download")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("150"), TEXT("150")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("200"), TEXT("250")))));
	}

	SECTION("A success after a failed import may be skipped")
	{
		CHECK_FALSE(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("150"), TEXT("150")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("300"), TEXT("300")))));
	}

	SECTION("An import with no download recorded yet may be skipped")
	{
		CHECK_FALSE(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Import"), TEXT("250"), TEXT("250")))));
	}

	SECTION("Fields this format does not know record nothing, so the import is kept")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(TEXT("\"Download\":{\"Revision\":\"200\"},\"Import\":{\"Revision\":\"200\"}"))));
	}

	SECTION("Revisions that are not numbers cannot be ordered, so the import is kept")
	{
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("abc"), TEXT("abc")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("250"), TEXT("250")))));
	}

	SECTION("A revision that only starts with a number is not one, so the import is kept")
	{
		// Read as 300 by a lenient parse, which would put this import after the download and skip it
		CHECK(KeepsImport(TestDirectory, MakeLocInfo(MakeStep(TEXT("Download"), TEXT("200"), TEXT("200")) + TEXT(",") + MakeStep(TEXT("Import"), TEXT("300abc"), TEXT("300abc")))));
	}

	SECTION("A malformed Steps object records nothing, so the import is kept")
	{
		CHECK(KeepsImport(TestDirectory, TEXT("{\"FormatVersion\":2,\"Steps\":null}")));
	}
}

}
