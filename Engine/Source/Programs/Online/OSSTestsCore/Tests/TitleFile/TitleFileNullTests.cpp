// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

#include "TestDriver.h"
#include "OnlineSubsystemCatchHelper.h"
#include "Helpers/TitleFile/TitleFileNullHelper.h"

#include "Interfaces/OnlineTitleFileInterface.h"
#include "Misc/CommandLine.h"

#define TITLEFILE_TAG "[suite_titlefile]"
#define TITLEFILE_NULL_TAG TITLEFILE_TAG "[titlefilenull][.NULL]"

#define TITLEFILE_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, TITLEFILE_TAG __VA_ARGS__)

// Every case gets its own folder (FTitleFileNullTestFolder) and its own Null instance (FTitleFileNullScopedInstance),
// so no case shares title file state with another. Declaration order matters: folder, then instance, then the local
// FTestDriver, so the driver is destroyed first, then the instance, then the folder.

namespace TitleFileNullTests
{
	IOnlineTitleFile& GetTitleFile(IOnlineSubsystem* OnlineSubsystem)
	{
		REQUIRE(OnlineSubsystem != nullptr);
		IOnlineTitleFilePtr TitleFile = OnlineSubsystem->GetTitleFileInterface();
		REQUIRE(TitleFile.IsValid());
		return *TitleFile;
	}

	void RequireScopedInstance(const FTitleFileNullTestFolder& Folder, const FTitleFileNullScopedInstance& Instance)
	{
		REQUIRE(Instance.WasCommandLineSet());
		REQUIRE(Instance.WasCommandLineRestored());
		REQUIRE(Instance.Get() != nullptr);
		REQUIRE(FString(FCommandLine::Get()) == Instance.GetSavedCommandLine());
		REQUIRE(!FString(FCommandLine::Get()).Contains(Folder.GetFolder()));
	}

	void RunOnInstance(const FTitleFileNullScopedInstance& Instance, FTestDriver& Driver, FTestPipeline&& Pipeline)
	{
		REQUIRE(Driver.AddPipeline(MoveTemp(Pipeline), FPipelineTestContext(TEXT("NULL"), Instance.GetInstanceName())));
		Driver.RunToCompletion();
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile EnumerateFiles completes once with success and GetFileList lists exactly the files in the folder", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			.EmplaceLambda([](IOnlineSubsystem* OnlineSubsystem)
				{
					// Nothing is listed before EnumerateFiles.
					TArray<FCloudFileHeader> Headers;
					TitleFileNullTests::GetTitleFile(OnlineSubsystem).GetFileList(Headers);
					CHECK(Headers.Num() == 0);
				})
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			.EmplaceLambda([&Folder](IOnlineSubsystem* OnlineSubsystem)
				{
					TArray<FCloudFileHeader> Headers;
					TitleFileNullTests::GetTitleFile(OnlineSubsystem).GetFileList(Headers);
					Headers.Sort([](const FCloudFileHeader& A, const FCloudFileHeader& B) { return A.FileName < B.FileName; });

					const TArray<FTitleFileNullTestFile>& Files = Folder.GetFiles();
					REQUIRE(Headers.Num() == Files.Num());
					for (int32 Index = 0; Index < Files.Num(); ++Index)
					{
						INFO("File: " << TCHAR_TO_UTF8(*Files[Index].FileName));
						CHECK(Headers[Index].FileName == Files[Index].FileName);
						CHECK(Headers[Index].FileSize == Files[Index].Contents.Num());
						// Pins current FOnlineTitleFileNull::EnumerateFiles behaviour: DLName is the full path (folder + file name); open question for the subsystem owner.
						CHECK(Headers[Index].DLName == FPaths::Combine(Folder.GetFolder(), Files[Index].FileName));
					}
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile ReadFile of a listed file completes once and GetFileContents returns its exact bytes", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	const FTitleFileNullTestFile& FileA = Folder.GetFile(TEXT("TitleFileNullTests_A.ini"));
	const FTitleFileNullTestFile& FileB = Folder.GetFile(TEXT("TitleFileNullTests_B.txt"));

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			.EmplaceLambda([&FileA](IOnlineSubsystem* OnlineSubsystem)
				{
					IOnlineTitleFile& TitleFile = TitleFileNullTests::GetTitleFile(OnlineSubsystem);
					const FString DLName = TitleFileNullFindDLName(TitleFile, FileA.FileName);
					REQUIRE(!DLName.IsEmpty());
					TArray<uint8> Contents;
					CHECK(!TitleFile.GetFileContents(DLName, Contents));
				})
			.EmplaceStep<FTitleFileNullReadFileStep>(FileA.FileName, true, true)
			.EmplaceStep<FTitleFileNullReadFileStep>(FileB.FileName, true, true)
			.EmplaceLambda([&FileA, &FileB](IOnlineSubsystem* OnlineSubsystem)
				{
					IOnlineTitleFile& TitleFile = TitleFileNullTests::GetTitleFile(OnlineSubsystem);
					for (const FTitleFileNullTestFile* File : { &FileA, &FileB })
					{
						INFO("File: " << TCHAR_TO_UTF8(*File->FileName));
						const FString DLName = TitleFileNullFindDLName(TitleFile, File->FileName);
						REQUIRE(!DLName.IsEmpty());
						TArray<uint8> Contents;
						CHECK(TitleFile.GetFileContents(DLName, Contents));
						CHECK(Contents.Num() > 0);
						CHECK(Contents == File->Contents);
					}
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile ReadFile of an empty listed file reads as 0 bytes", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	const FTitleFileNullTestFile& EmptyFile = Folder.GetFile(TEXT("TitleFileNullTests_Empty.ini"));
	REQUIRE(EmptyFile.Contents.Num() == 0);
	const FTitleFileNullTestFile& FileA = Folder.GetFile(TEXT("TitleFileNullTests_A.ini"));

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			// Positive control: a non-empty file reads with its exact bytes in the same setup.
			.EmplaceStep<FTitleFileNullReadFileStep>(FileA.FileName, true, true)
			.EmplaceStep<FTitleFileNullReadFileStep>(EmptyFile.FileName, true, true)
			.EmplaceLambda([&EmptyFile, &FileA](IOnlineSubsystem* OnlineSubsystem)
				{
					IOnlineTitleFile& TitleFile = TitleFileNullTests::GetTitleFile(OnlineSubsystem);
					const FString DLNameA = TitleFileNullFindDLName(TitleFile, FileA.FileName);
					REQUIRE(!DLNameA.IsEmpty());
					TArray<uint8> ContentsA;
					CHECK(TitleFile.GetFileContents(DLNameA, ContentsA));
					CHECK(ContentsA.Num() > 0);
					CHECK(ContentsA == FileA.Contents);

					const FString DLName = TitleFileNullFindDLName(TitleFile, EmptyFile.FileName);
					REQUIRE(!DLName.IsEmpty());
					TArray<uint8> Contents;
					Contents.Add(0xFF); // Must be overwritten by GetFileContents.
					CHECK(TitleFile.GetFileContents(DLName, Contents));
					CHECK(Contents.Num() == 0);
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile ReadFile of a name that is not listed returns false and fires no delegate", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	const FTitleFileNullTestFile& FileA = Folder.GetFile(TEXT("TitleFileNullTests_A.ini"));
	const FString MissingName = FPaths::Combine(Folder.GetFolder(), TEXT("TitleFileNullTests_Missing.ini"));

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			// Positive control: a listed file reads in the same setup.
			.EmplaceStep<FTitleFileNullReadFileStep>(FileA.FileName, true, true)
			.EmplaceStep<FTitleFileNullReadFileStep>(MissingName, false, false)
			.EmplaceLambda([&MissingName](IOnlineSubsystem* OnlineSubsystem)
				{
					IOnlineTitleFile& TitleFile = TitleFileNullTests::GetTitleFile(OnlineSubsystem);
					CHECK(TitleFileNullFindDLName(TitleFile, TEXT("TitleFileNullTests_Missing.ini")).IsEmpty());
					// Pins current FOnlineTitleFileNull::ReadFile behaviour: it caches an empty entry for the name before the header lookup fails, so GetFileContents then returns true with 0 bytes; open question for the subsystem owner.
					TArray<uint8> Contents;
					CHECK(TitleFile.GetFileContents(MissingName, Contents));
					CHECK(Contents.Num() == 0);
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile ReadFile takes the listed DLName, not the bare FileName", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	const FTitleFileNullTestFile& FileB = Folder.GetFile(TEXT("TitleFileNullTests_B.txt"));

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			// Pins current FOnlineTitleFileNull::ReadFile behaviour: GetCloudFileHeader matches the header's DLName (full path), so the listed FileName alone is not found; open question for the subsystem owner.
			.EmplaceStep<FTitleFileNullReadFileStep>(FileB.FileName, false, false)
			// Positive control: the same file read by its DLName.
			.EmplaceStep<FTitleFileNullReadFileStep>(FileB.FileName, true, true)
			.EmplaceLambda([&FileB](IOnlineSubsystem* OnlineSubsystem)
				{
					IOnlineTitleFile& TitleFile = TitleFileNullTests::GetTitleFile(OnlineSubsystem);
					const FString DLName = TitleFileNullFindDLName(TitleFile, FileB.FileName);
					REQUIRE(!DLName.IsEmpty());
					CHECK(DLName != FileB.FileName);
					TArray<uint8> Contents;
					CHECK(TitleFile.GetFileContents(DLName, Contents));
					CHECK(Contents == FileB.Contents);
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile ClearFile removes one cached file and ClearFiles removes all", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	const FTitleFileNullTestFile& FileA = Folder.GetFile(TEXT("TitleFileNullTests_A.ini"));
	const FTitleFileNullTestFile& FileB = Folder.GetFile(TEXT("TitleFileNullTests_B.txt"));

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			.EmplaceStep<FTitleFileNullReadFileStep>(FileA.FileName, true, true)
			.EmplaceStep<FTitleFileNullReadFileStep>(FileB.FileName, true, true)
			.EmplaceLambda([&FileA, &FileB, &Folder](IOnlineSubsystem* OnlineSubsystem)
				{
					IOnlineTitleFile& TitleFile = TitleFileNullTests::GetTitleFile(OnlineSubsystem);
					const FString DLNameA = TitleFileNullFindDLName(TitleFile, FileA.FileName);
					const FString DLNameB = TitleFileNullFindDLName(TitleFile, FileB.FileName);
					REQUIRE(!DLNameA.IsEmpty());
					REQUIRE(!DLNameB.IsEmpty());

					TArray<uint8> Contents;
					REQUIRE(TitleFile.GetFileContents(DLNameA, Contents));
					REQUIRE(Contents == FileA.Contents);
					REQUIRE(TitleFile.GetFileContents(DLNameB, Contents));
					REQUIRE(Contents == FileB.Contents);

					CHECK(TitleFile.ClearFile(DLNameA));
					CHECK(!TitleFile.GetFileContents(DLNameA, Contents));
					// The other cached file is untouched.
					CHECK(TitleFile.GetFileContents(DLNameB, Contents));
					CHECK(Contents == FileB.Contents);
					// Clearing a name that is not cached returns false.
					CHECK(!TitleFile.ClearFile(DLNameA));
					CHECK(!TitleFile.ClearFile(FPaths::Combine(Folder.GetFolder(), TEXT("TitleFileNullTests_Missing.ini"))));

					CHECK(TitleFile.ClearFiles());
					CHECK(!TitleFile.GetFileContents(DLNameB, Contents));

					// The cache is cleared, not the enumerated list.
					TArray<FCloudFileHeader> Headers;
					TitleFile.GetFileList(Headers);
					CHECK(Headers.Num() == Folder.GetFiles().Num());
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

TITLEFILE_TEST_CASE("Verify Null TitleFile EnumerateFiles on the default instance without a local path fails with a delegate", TITLEFILE_NULL_TAG)
{
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only case: reads the per-case folder through FOnlineTitleFileNull."); }

	FString ExistingPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("TitleFileLocalPath="), ExistingPath))
	{
		SKIP("The run's command line sets -TitleFileLocalPath=, so the default instance has a local path.");
	}

	FTitleFileNullTestFolder Folder;
	REQUIRE(Folder.IsValid());
	FTitleFileNullScopedInstance Instance(Folder.GetFolder());
	TitleFileNullTests::RequireScopedInstance(Folder, Instance);

	{
		FTestDriver LocalDriver;
		FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
			// Positive control: the per-case instance with a local path succeeds.
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(Folder)
			// Pins current FOnlineTitleFileNull::EnumerateFiles behaviour without a local path: returns false and fires the delegate with this error; open question for the subsystem owner.
			.EmplaceStep<FTitleFileNullEnumerateFilesStep>(false, TEXT("-TitleFileLocalPath= was not specified on the commandline."), FName(TEXT("NULL")))
			.EmplaceLambda([&Folder](IOnlineSubsystem* OnlineSubsystem)
				{
					TArray<FCloudFileHeader> Headers;
					TitleFileNullTests::GetTitleFile(OnlineSubsystem).GetFileList(Headers);
					CHECK(Headers.Num() == Folder.GetFiles().Num());

					IOnlineSubsystem* DefaultSubsystem = IOnlineSubsystem::Get(FName(TEXT("NULL")));
					REQUIRE(DefaultSubsystem != nullptr);
					CHECK(DefaultSubsystem != OnlineSubsystem);
					TArray<FCloudFileHeader> DefaultHeaders;
					TitleFileNullTests::GetTitleFile(DefaultSubsystem).GetFileList(DefaultHeaders);
					CHECK(DefaultHeaders.Num() == 0);
				});
		TitleFileNullTests::RunOnInstance(Instance, LocalDriver, MoveTemp(LocalPipeline));
	}
}

// Not covered: EnumerateFiles with a local path that does not exist, because FOnlineTitleFileNull::EnumerateFiles hits an ensure on that path.

#endif // PLATFORM_DESKTOP
