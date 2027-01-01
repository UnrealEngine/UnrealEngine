// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationStepTextLocalizationResource.h"

#include "Algo/Count.h"
#include "HAL/FileManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "LocalizationPipelineTestUtil.h"
#include "LocalizationSourceControlUtil.h"
#include "LocTextHelper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** Records the files it is asked to check out. The step writes the cultures in parallel. */
	class FRecordingSCC : public FLocalizationSCC
	{
	public:
		FRecordingSCC()
			: FLocalizationSCC(EInitSCC::Never)
		{
		}

		virtual bool CheckOutFile(const FString& InFile, FText& OutError) override
		{
			FScopeLock Lock(&CriticalSection);
			const FString Filename = FPaths::GetCleanFilename(FPaths::GetPath(InFile)) / FPaths::GetCleanFilename(InFile);
			CheckedOutFilenames.Add(Filename);
			if (FString Contents; FFileHelper::LoadFileToString(Contents, *InFile) && Contents == StaleContents)
			{
				CheckedOutBeforeWriteFilenames.Add(Filename);
			}
			return true;
		}

		static constexpr const TCHAR* StaleContents = TEXT("stale");

		TArray<FString> CheckedOutFilenames;
		/** The files that still had StaleContents when they were checked out. */
		TArray<FString> CheckedOutBeforeWriteFilenames;

	private:
		FCriticalSection CriticalSection;
	};
}

TEST_CASE("System::Localization::Pipeline::TextLocalizationResourceStep::Run", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	const FString TargetPath = FPaths::ConvertRelativePathToFull(TestDirectory.GetPath() / TEXT("Target"));

	{
		FLocTextHelper LocTextHelper(TargetPath, TEXT("Target.manifest"), TEXT("Target.archive"), TEXT("en"), { TEXT("de") }, nullptr);
		REQUIRE(LocTextHelper.LoadAll(ELocTextHelperLoadFlags::Create));
		FManifestContext ManifestContext;
		ManifestContext.Key = TEXT("Hello");
		ManifestContext.SourceLocation = TEXT("Test");
		REQUIRE(LocTextHelper.AddSourceText(TEXT("TestNamespace"), FLocItem(TEXT("Hello")), ManifestContext));
		REQUIRE(LocTextHelper.AddTranslation(TEXT("en"), TEXT("TestNamespace"), TEXT("Hello"), nullptr, FLocItem(TEXT("Hello")), FLocItem(TEXT("Hello")), /*bIsOptional*/false));
		REQUIRE(LocTextHelper.AddTranslation(TEXT("de"), TEXT("TestNamespace"), TEXT("Hello"), nullptr, FLocItem(TEXT("Hello")), FLocItem(TEXT("Hallo")), /*bIsOptional*/false));
		REQUIRE(LocTextHelper.SaveAll());
	}

	const FString ConfigPath = FPaths::ConvertRelativePathToFull(TestDirectory.GetPath() / TEXT("Target_Compile.ini"));
	REQUIRE(WriteTestFile(ConfigPath, FString::Printf(
		TEXT("[CommonSettings]\nSourcePath=%s\nDestinationPath=%s\nManifestName=Target.manifest\nArchiveName=Target.archive\nResourceName=Target.locres\nNativeCulture=en\nCulturesToGenerate=en\nCulturesToGenerate=de\n"),
		*TargetPath, *TargetPath)));

	const TSharedRef<FRecordingSCC> SourceControl = MakeShared<FRecordingSCC>();
	FStepContext Context(FConfigReader(ConfigPath, TEXT("GatherTextStep0")), MakeShared<FLocTextHelper>(TEXT("Target"), nullptr));
	Context.SourceControlInfo = SourceControl;

	const TArray<FString> OutputFilenames = { TEXT("Target/Target.locmeta"), TEXT("en/Target.locres"), TEXT("de/Target.locres") };
	REQUIRE(FTextLocalizationResourceStep().Run(Context));

	FTextLocalizationResource LocRes;
	REQUIRE(LocRes.LoadFromFile(TargetPath / TEXT("de/Target.locres"), /*Priority*/0));
	const FTextLocalizationResource::FEntry* Entry = LocRes.Entries.Find(FTextId(TEXT("TestNamespace"), TEXT("Hello")));
	REQUIRE(Entry);
	CHECK(*Entry->LocalizedString == TEXT("Hallo"));

	SECTION("Each new file is added to source control once")
	{
		for (const FString& OutputFilename : OutputFilenames)
		{
			CHECK(Algo::Count(SourceControl->CheckedOutFilenames, OutputFilename) == 1);
		}
	}

	SECTION("Files that come out the same are neither written nor checked out")
	{
		const FDateTime OldTimestamp(2020, 1, 1);
		const FString LocResPath = TargetPath / TEXT("de/Target.locres");
		REQUIRE(IFileManager::Get().SetTimeStamp(*LocResPath, OldTimestamp));
		SourceControl->CheckedOutFilenames.Reset();

		REQUIRE(FTextLocalizationResourceStep().Run(Context));
		CHECK(IFileManager::Get().GetTimeStamp(*LocResPath) == OldTimestamp);
		for (const FString& OutputFilename : OutputFilenames)
		{
			CHECK(Algo::Count(SourceControl->CheckedOutFilenames, OutputFilename) == 0);
		}
	}

	SECTION("A changed file is checked out before it is replaced, and again after")
	{
		const FString LocResPath = TargetPath / TEXT("de/Target.locres");
		REQUIRE(WriteTestFile(LocResPath, FRecordingSCC::StaleContents));
		SourceControl->CheckedOutFilenames.Reset();

		REQUIRE(FTextLocalizationResourceStep().Run(Context));
		CHECK(Algo::Count(SourceControl->CheckedOutFilenames, FString(TEXT("de/Target.locres"))) == 2);
		CHECK(Algo::Count(SourceControl->CheckedOutFilenames, FString(TEXT("en/Target.locres"))) == 0);
		CHECK(SourceControl->CheckedOutBeforeWriteFilenames == TArray<FString>{ TEXT("de/Target.locres") });

		FTextLocalizationResource ReplacedLocRes;
		REQUIRE(ReplacedLocRes.LoadFromFile(LocResPath, /*Priority*/0));
		const FTextLocalizationResource::FEntry* ReplacedEntry = ReplacedLocRes.Entries.Find(FTextId(TEXT("TestNamespace"), TEXT("Hello")));
		REQUIRE(ReplacedEntry);
		CHECK(*ReplacedEntry->LocalizedString == TEXT("Hallo"));
	}
}

}
