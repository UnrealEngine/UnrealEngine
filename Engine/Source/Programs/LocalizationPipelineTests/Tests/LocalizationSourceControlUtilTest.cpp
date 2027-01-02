// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "LocalizationSourceControlUtil.h"

#include "Async/Async.h"
#include "HAL/Event.h"
#include "HAL/PlatformFileManager.h"
#include "ISourceControlModule.h"
#include "LocalizationPipelineTestUtil.h"
#include "Misc/Paths.h"
#include "SourceControlOperations.h"
#include "TestHarness.h"
#include "Tests/FakeSourceControlProvider.h"

namespace UE::Localization::Pipeline::Tests
{

using UE::SourceControl::Testing::FFakeSourceControlProvider;
using UE::SourceControl::Testing::FFakeSourceControlStateData;
using UE::SourceControl::Testing::FScopedFakeSourceControl;

TEST_CASE("System::Localization::Pipeline::SourceControlUtil::FakeProviderRestoresConnection", "[LocalizationPipeline]")
{
	for (const bool bWasAvailable : { true, false })
	{
		FScopedFakeSourceControl Previous;
		Previous.GetFake().bIsAvailable = bWasAvailable;
		{
			FScopedFakeSourceControl SourceControl;
			REQUIRE(&ISourceControlModule::Get().GetProvider() == &SourceControl.GetFake());
			// A real provider loses its connection when it is replaced
			Previous.GetFake().bIsAvailable = false;
		}
		CHECK(&ISourceControlModule::Get().GetProvider() == &Previous.GetFake());
		CHECK(Previous.GetFake().IsAvailable() == bWasAvailable);
		CHECK(Previous.GetFake().NumConnects == (bWasAvailable ? 1 : 0));
	}
}

TEST_CASE("System::Localization::Pipeline::SourceControlUtil::FLocalizationSCC", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	const FString FirstFile = FPaths::ConvertRelativePathToFull(TestDirectory.GetPath() / TEXT("First.po"));
	const FString SecondFile = FPaths::ConvertRelativePathToFull(TestDirectory.GetPath() / TEXT("Second.po"));
	REQUIRE(WriteTestFile(FirstFile, TEXT("First")));
	REQUIRE(WriteTestFile(SecondFile, TEXT("Second")));

	FScopedFakeSourceControl SourceControl;
	FFakeSourceControlProvider& Provider = SourceControl.GetFake();
	FLocalizationSCC LocalizationSCC(FLocalizationSCC::EInitSCC::Never);
	FText Error;

	FFakeSourceControlStateData Modified;
	Modified.bIsCheckedOut = true;
	Modified.bIsModified = true;

	FFakeSourceControlStateData Unchanged;
	Unchanged.bIsCheckedOut = true;

	SECTION("A file is checked out once")
	{
		CHECK(LocalizationSCC.CheckOutFile(FirstFile, Error));
		CHECK(LocalizationSCC.CheckOutFile(FirstFile, Error));
		CHECK(Provider.NumCheckOuts == 1);
		CHECK(Provider.LastCheckedOutFiles == TArray<FString>{ FirstFile });
	}

	SECTION("A file someone else has checked out is an error")
	{
		FFakeSourceControlStateData CheckedOutOther;
		CheckedOutOther.bIsCheckedOutOther = true;
		CheckedOutOther.CheckedOutOther = TEXT("Someone");
		Provider.SetStateFor(FirstFile, CheckedOutOther);

		CHECK_FALSE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		CHECK_FALSE(Error.IsEmpty());
		CHECK(Provider.NumCheckOuts == 0);
	}

	SECTION("A parallel block opens its files in one batch, when it ends")
	{
		FFakeSourceControlStateData Untracked;
		Untracked.bIsSourceControlled = false;
		Untracked.bCanAdd = true;
		Provider.SetStateFor(SecondFile, Untracked);

		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		REQUIRE(PlatformFile.SetReadOnly(*FirstFile, true));

		LocalizationSCC.BeginParallelTasks();
		CHECK(LocalizationSCC.CheckOutFile(FirstFile, Error));
		CHECK(LocalizationSCC.CheckOutFile(SecondFile, Error));
		CHECK(Provider.NumCheckOuts == 0);
		CHECK(Provider.NumMarkForAdds == 0);
		// The caller writes the file before the block ends
		CHECK_FALSE(PlatformFile.IsReadOnly(*FirstFile));

		CHECK(LocalizationSCC.EndParallelTasks(Error));
		CHECK(Provider.NumCheckOuts == 1);
		CHECK(Provider.LastCheckedOutFiles == TArray<FString>{ FirstFile });
		CHECK(Provider.NumMarkForAdds == 1);
		CHECK(Provider.LastMarkedForAddFiles == TArray<FString>{ SecondFile });
	}

	SECTION("Only the files that changed are submitted")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		REQUIRE(LocalizationSCC.CheckOutFile(SecondFile, Error));
		// The second file keeps its default state, which is that of a file that isn't open
		Provider.SetStateFor(FirstFile, Modified);

		int32 NumCheckedIn = INDEX_NONE;
		CHECK(LocalizationSCC.CheckinFiles(FText::AsCultureInvariant(TEXT("Test description")), Error, NumCheckedIn));
		CHECK(NumCheckedIn == 1);
		CHECK(Provider.LastSubmittedFiles == TArray<FString>{ FirstFile });
		CHECK(Provider.LastSubmittedDescription == TEXT("Test description"));

		// Nothing is left to submit
		Provider.LastSubmittedFiles.Reset();
		CHECK(LocalizationSCC.CheckinFiles(FText::AsCultureInvariant(TEXT("Again")), Error, NumCheckedIn));
		CHECK(NumCheckedIn == 0);
		CHECK(Provider.LastSubmittedFiles.IsEmpty());
	}

	SECTION("Reverting unchanged files leaves the changed ones open")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		REQUIRE(LocalizationSCC.CheckOutFile(SecondFile, Error));
		Provider.SetStateFor(FirstFile, Modified);
		Provider.SetStateFor(SecondFile, Unchanged);

		CHECK(LocalizationSCC.RevertUnchangedFiles(Error));
		CHECK(Provider.NumReverts == 1);
		CHECK(Provider.LastRevertedFiles == TArray<FString>{ SecondFile });
	}

	SECTION("Cleaning up reverts every file it checked out, and no other")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		Provider.SetStateFor(FirstFile, Modified);
		Provider.SetStateFor(SecondFile, Modified);

		CHECK(LocalizationSCC.CleanUp(Error));
		CHECK(Provider.NumReverts == 1);
		CHECK(Provider.LastRevertedFiles == TArray<FString>{ FirstFile });

		CHECK(LocalizationSCC.CleanUp(Error));
		CHECK(Provider.NumReverts == 1);
	}

	SECTION("Files opened elsewhere are submitted once they are tracked")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		CHECK(LocalizationSCC.IsTrackedFile(FirstFile));
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(SecondFile));

		LocalizationSCC.TrackCheckedOutFiles({ SecondFile });
		CHECK(LocalizationSCC.IsTrackedFile(SecondFile));
		CHECK(Provider.NumCheckOuts == 1);

		Provider.SetStateFor(FirstFile, Modified);
		Provider.SetStateFor(SecondFile, Modified);
		int32 NumCheckedIn = INDEX_NONE;
		CHECK(LocalizationSCC.CheckinFiles(FText::AsCultureInvariant(TEXT("Test description")), Error, NumCheckedIn));
		CHECK(NumCheckedIn == 2);
		CHECK(Provider.LastSubmittedFiles.Contains(SecondFile));
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(FirstFile));
	}

	SECTION("Files that must not be tracked are neither checked out nor tracked")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(SecondFile, Error));
		LocalizationSCC.SetFilesNotToTrack({ FirstFile, SecondFile });
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(SecondFile));

		CHECK(LocalizationSCC.CheckOutFile(FirstFile, Error));
		LocalizationSCC.TrackCheckedOutFiles({ FirstFile });
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(FirstFile));
		CHECK(Provider.NumCheckOuts == 1);
	}

	SECTION("Revision queries report what the provider answers")
	{
		bool bIsNewer = true;
		CHECK(LocalizationSCC.IsRevisionNewer(TEXT("2"), TEXT("1"), bIsNewer, Error));
		// The fake provider says that all revisions are the same
		CHECK_FALSE(bIsNewer);

		TArray<FGetChangedFiles::FChangedFile> ChangedFiles;
		ChangedFiles.AddDefaulted();
		CHECK(LocalizationSCC.GetChangedFiles(TEXT("1"), TEXT("2"), { FirstFile }, ChangedFiles, Error));
		CHECK(ChangedFiles.IsEmpty());

		Provider.OperationsToFail = { TEXT("CompareRevisions"), TEXT("GetChangedFiles") };
		Provider.FailureErrorMessages = { FText::AsCultureInvariant(TEXT("Unknown revision")) };
		CHECK_FALSE(LocalizationSCC.IsRevisionNewer(TEXT("2"), TEXT("x"), bIsNewer, Error));
		CHECK(Error.ToString() == TEXT("Unknown revision"));
		Error = FText::GetEmpty();
		CHECK_FALSE(LocalizationSCC.GetChangedFiles(TEXT("x"), TEXT("2"), { FirstFile }, ChangedFiles, Error));
		CHECK(Error.ToString() == TEXT("Unknown revision"));
	}

	SECTION("A check-out on another thread runs on the game thread through the dispatcher")
	{
		FEventRef Requested;
		FEventRef Completed;
		const TFunctionRef<void()>* RequestedFunction = nullptr;
		LocalizationSCC.SetGameThreadDispatcher([&Requested, &Completed, &RequestedFunction](TFunctionRef<void()> Function)
		{
			RequestedFunction = &Function;
			Requested->Trigger();
			Completed->Wait();
		});

		TFuture<bool> Result = Async(EAsyncExecution::Thread, [&LocalizationSCC, &FirstFile]()
		{
			FText ThreadError;
			return LocalizationSCC.CheckOutFile(FirstFile, ThreadError);
		});
		const bool bWasRequested = Requested->Wait(FTimespan::FromSeconds(30));
		CHECK(bWasRequested);
		if (bWasRequested)
		{
			CHECK(Provider.NumCheckOuts == 0);
			(*RequestedFunction)();
			CHECK(Provider.NumCheckOuts == 1);
		}
		// Lets the thread finish in every case, as it uses the locals of this test
		Completed->Trigger();
		CHECK(Result.Get());
		LocalizationSCC.SetGameThreadDispatcher(nullptr);
	}

	// Catches: a file that could not be checked out keeps the local changes and is later submitted, or the one that was
	// checked out is forgotten and stays open.
	SECTION("A parallel block that can't open a file restores that file, and keeps track of the others")
	{
		FFakeSourceControlStateData CheckedOutOther;
		CheckedOutOther.bIsCheckedOutOther = true;
		Provider.SetStateFor(FirstFile, Modified);
		Provider.SetStateFor(SecondFile, CheckedOutOther);

		LocalizationSCC.BeginParallelTasks();
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		REQUIRE(LocalizationSCC.CheckOutFile(SecondFile, Error));
		CHECK_FALSE(LocalizationSCC.EndParallelTasks(Error));

		CHECK(Error.ToString().Contains(SecondFile));
		CHECK_FALSE(Error.ToString().Contains(FirstFile));
		CHECK(Provider.NumSyncs == 1);
		CHECK(Provider.LastSyncedFiles == TArray<FString>{ SecondFile });
		// Only a forced sync replaces a changed file that isn't open, and another revision than the synced one could add changes
		CHECK(Provider.bLastSyncWasForced);
		CHECK(Provider.bLastSyncWasToLastSynced);
		CHECK(LocalizationSCC.IsTrackedFile(FirstFile));
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(SecondFile));
	}

	// Catches: a reverted file is still submitted, or a failed revert makes the wrapper forget a file that is still open.
	SECTION("A reverted file is no longer tracked, unless the revert failed")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		REQUIRE(LocalizationSCC.CheckOutFile(SecondFile, Error));

		Provider.OperationsToFail = { TEXT("Revert") };
		CHECK_FALSE(LocalizationSCC.RevertFile(FirstFile, Error));
		CHECK(LocalizationSCC.IsTrackedFile(FirstFile));

		Provider.OperationsToFail.Reset();
		CHECK(LocalizationSCC.RevertFile(FirstFile, Error));
		CHECK(Provider.LastRevertedFiles == TArray<FString>{ FirstFile });
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(FirstFile));
		CHECK(LocalizationSCC.IsTrackedFile(SecondFile));
	}

	// Catches: the files of a failed clean-up are forgotten, so that a second try reports success and leaves them open.
	SECTION("A failed clean-up can be tried again")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		Provider.SetStateFor(FirstFile, Modified);

		Provider.OperationsToFail = { TEXT("Revert") };
		CHECK_FALSE(LocalizationSCC.CleanUp(Error));
		CHECK(Error.ToString().Contains(FirstFile));
		CHECK(LocalizationSCC.IsTrackedFile(FirstFile));

		Provider.OperationsToFail.Reset();
		CHECK(LocalizationSCC.CleanUp(Error));
		CHECK(Provider.LastRevertedFiles == TArray<FString>{ FirstFile });
		CHECK_FALSE(LocalizationSCC.IsTrackedFile(FirstFile));
	}

	// Catches: a failed check-in is reported as done, or loses the files it should have submitted.
	SECTION("A failed check-in submits nothing and can be tried again")
	{
		REQUIRE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		Provider.SetStateFor(FirstFile, Modified);

		Provider.OperationsToFail = { TEXT("CheckIn") };
		int32 NumCheckedIn = INDEX_NONE;
		CHECK_FALSE(LocalizationSCC.CheckinFiles(FText::AsCultureInvariant(TEXT("Test description")), Error, NumCheckedIn));
		CHECK_FALSE(Error.IsEmpty());
		CHECK(NumCheckedIn == 0);

		Provider.OperationsToFail.Reset();
		CHECK(LocalizationSCC.CheckinFiles(FText::AsCultureInvariant(TEXT("Test description")), Error, NumCheckedIn));
		CHECK(NumCheckedIn == 1);
		CHECK(Provider.LastSubmittedFiles == TArray<FString>{ FirstFile });
	}

	SECTION("Nothing is checked out without a connection")
	{
		Provider.bIsAvailable = false;
		CHECK_FALSE(LocalizationSCC.CheckOutFile(FirstFile, Error));
		CHECK_FALSE(Error.IsEmpty());
		CHECK(Provider.NumCheckOuts == 0);
	}
}

TEST_CASE("System::Localization::Pipeline::SourceControlUtil::FLocalizationReadOnlySCC", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	const FString File = FPaths::ConvertRelativePathToFull(TestDirectory.GetPath() / TEXT("Test.po"));
	REQUIRE(WriteTestFile(File, TEXT("Test")));

	FScopedFakeSourceControl SourceControl;
	FFakeSourceControlProvider& Provider = SourceControl.GetFake();
	FLocalizationReadOnlySCC LocalizationSCC(FLocalizationSCC::EInitSCC::Never);
	FText Error;

	CHECK(LocalizationSCC.CheckOutFile(File, Error));
	LocalizationSCC.BeginParallelTasks();
	CHECK(LocalizationSCC.CheckOutFile(File, Error));
	CHECK(LocalizationSCC.EndParallelTasks(Error));

	int32 NumCheckedIn = INDEX_NONE;
	CHECK(LocalizationSCC.CheckinFiles(FText::AsCultureInvariant(TEXT("Test description")), Error, NumCheckedIn));
	CHECK(NumCheckedIn == 0);
	CHECK(LocalizationSCC.RevertFile(File, Error));
	CHECK(LocalizationSCC.CleanUp(Error));

	CHECK(Provider.NumCheckOuts == 0);
	CHECK(Provider.NumMarkForAdds == 0);
	CHECK(Provider.NumReverts == 0);
	CHECK(Provider.LastSubmittedFiles.IsEmpty());
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
