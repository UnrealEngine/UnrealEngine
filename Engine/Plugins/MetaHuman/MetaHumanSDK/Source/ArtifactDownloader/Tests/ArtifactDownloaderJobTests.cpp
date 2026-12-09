// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"

#include "ArtifactDownloaderGetTestRun.h"
#include "ArtifactDownloaderTestFixture.h"
#include "ArtifactLocalStore.h"

// Get tests against the Python mock, through a subsystem of the test's own. Rows of the Tests page.

namespace UE::ArtifactDownloader::JobTestPrivate
{
using namespace UE::ArtifactDownloader::Tests;

/** Where the mock cuts the stream in the drop tests. */
constexpr int64 DropAt = 150000;

/** Bytes of filler in a part that a test writes itself. */
constexpr int64 FillerBytes = 1000;

/** The service's sentence in the Refused rows. */
const TCHAR* const RefusedSentence = TEXT("This item is not available in your country.");

/** An agreement as a caller passes it: accepted at Version. */
[[nodiscard]] FArtifactAgreement MakeAccepted(const TCHAR* Id, const int32 Version)
{
	FArtifactAgreement Agreement;
	Agreement.Id = Id;
	Agreement.Version = Version;
	return Agreement;
}

/** Ok, with the version the Get was to end on. */
void CheckOkVersion(FGetTestRun& Run, const FGetCall& Call, const TCHAR* Version)
{
	if (Call.Code() == EArtifactOutcome::Ok)
	{
		Run.Test.TestEqual(*(Call.Name + TEXT(": the outcome's Version")), Call.Outcome->Version, FString(Version));
	}
}

/** BytesDone never goes down from one progress call to the next. */
bool BytesOnlyRise(const FGetCall& Call)
{
	for (int32 Index = 1; Index < Call.Progress.Num(); ++Index)
	{
		if (Call.Progress[Index].BytesDone < Call.Progress[Index - 1].BytesDone)
		{
			return false;
		}
	}
	return true;
}

/** The filler part of 1.0.0 is on disk as the test wrote it. */
void CheckFillerKept(FGetTestRun& Run, const FString& Name)
{
	Run.Test.TestEqual(*(Name + TEXT(": the part is kept as it was")), Run.PartSize(ItemA, TEXT("1.0.0")), FillerBytes);
}
} // namespace UE::ArtifactDownloader::JobTestPrivate

// A Get that works

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadLeavesFileAndRecordTest,
    "ArtifactDownloader.DownloadLeavesFileAndRecord",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadLeavesFileAndRecordTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Download"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	// The target's folders do not exist yet.
	const FString Target = Run->Folder.Folder / TEXT("New") / TEXT("Deeper") / TEXT("Model.bin");
	Run->Get(
	    TEXT("Into a new folder"),
	    Run->MakeGet(ItemA, TEXT("1.0.0"), Target),
	    EArtifactOutcome::Ok,
	    [Run, Target](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.0.0"));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.0.0"), FileSize, Target);
		    Run->Test.TestFalse(TEXT("Into a new folder: no part file remains"), Run->HasAnyPart(Target));
		    Run->Test.TestEqual(TEXT("Into a new folder: the target and the record are the only files"), Run->CountFiles(), 2);
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200"));
		    Run->Test.TestEqual(TEXT("Into a new folder: GetLocalVersion"), Run->LocalVersion(ItemA, Target).Get(FString()), FString(TEXT("1.0.0")));
	    }
	);
	Run->CheckTargetHash(TEXT("Into a new folder"), ItemA, TEXT("1.0.0"), Target);

	// Files that only look like ours: not hex, 7 hex, another target's part and record.
	const TArray<FString> Lookalikes = {
		Target + TEXT(".zzzzzzzz.part"),
		Target + TEXT(".0a1b2c3.part"),
		Run->Folder.Folder / TEXT("New") / TEXT("Deeper") / TEXT("Other.bin.0a1b2c3d.part"),
		Target + TEXT("x.artifact"),
	};
	Run->Then(
	    TEXT("Write the lookalikes"),
	    [Run, Lookalikes]()
	    {
		    for (const FString& Lookalike : Lookalikes)
		    {
			    if (!FFileHelper::SaveStringToFile(TEXT("not ours"), *Lookalike))
			    {
				    Run->Fail(TEXT("Could not write a lookalike file."));
			    }
		    }
	    }
	);
	Run->Get(
	    TEXT("Another version next to lookalikes"),
	    Run->MakeGet(ItemA, TEXT("1.1.0"), Target),
	    EArtifactOutcome::Ok,
	    [Run, Target, Lookalikes](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.1.0"));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.1.0"), SmallSize, Target);
		    Run->Test.TestFalse(TEXT("Next to lookalikes: no part file remains"), Run->HasAnyPart(Target));
		    for (const FString& Lookalike : Lookalikes)
		    {
			    FString Text;
			    Run->Test.TestTrue(
			        TEXT("Next to lookalikes: a file that only looks like ours is left alone"),
			        FFileHelper::LoadFileToString(Text, *Lookalike) && Text == TEXT("not ours")
			    );
		    }
	    }
	);
	Run->CheckTargetHash(TEXT("Another version"), ItemA, TEXT("1.1.0"), Target);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactProgressRunsInOrderTest, "ArtifactDownloader.ProgressRunsInOrder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactProgressRunsInOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Progress"));

	// About 3 s of stream.
	if (!Run->Start(MockConfig(TEXT("{'call':'storage','bytesPerSecond':100000}"))))
	{
		return false;
	}

	Run->Get(
	    TEXT("Slow Get"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestEqual(TEXT("Slow Get: the states in order"), Call.StateOrder(), FString(TEXT("FetchingLink Downloading Verifying Finishing Done")));
		    Test.TestTrue(TEXT("Slow Get: BytesDone never goes down"), BytesOnlyRise(Call));
		    Test.TestEqual(TEXT("Slow Get: BytesDone ends at the file's size"), Call.BytesDone(), FileSize);
		    if (Test.TestTrue(TEXT("Slow Get: progress was reported"), !Call.Progress.IsEmpty()))
		    {
			    Test.TestEqual(TEXT("Slow Get: BytesTotal ends at the file's size"), Call.Progress.Last().BytesTotal, FileSize);
			    Test.TestEqual(TEXT("Slow Get: Version at the end"), Call.Progress.Last().Version, FString(TEXT("1.0.0")));
		    }
		    Test.TestEqual(TEXT("Slow Get: one attempt"), Call.MaxAttempt(), 1);

		    int32 ByteUpdates = 0;
		    double FirstDownloading = 0.0;
		    double LastDownloading = 0.0;
		    for (int32 Index = 0; Index < Call.Progress.Num(); ++Index)
		    {
			    const FArtifactProgress& Entry = Call.Progress[Index];
			    Test.TestTrue(TEXT("Slow Get: BytesTotal is 0 or the file's size"), Entry.BytesTotal == 0 || Entry.BytesTotal == FileSize);
			    Test.TestTrue(TEXT("Slow Get: RetryInSeconds is 0 outside WaitingToRetry"), Entry.RetryInSeconds == 0.f);
			    if (Entry.State != EArtifactDownloaderState::Downloading)
			    {
				    continue;
			    }
			    if (FirstDownloading == 0.0)
			    {
				    FirstDownloading = Call.ProgressTimes[Index];
			    }
			    LastDownloading = Call.ProgressTimes[Index];

			    // Not the state change itself.
			    if (Index > 0 && Call.Progress[Index - 1].State == EArtifactDownloaderState::Downloading)
			    {
				    ++ByteUpdates;
			    }
		    }
		    const double Seconds = LastDownloading - FirstDownloading;
		    Test.TestTrue(
		        *FString::Printf(TEXT("Slow Get: at most 4 byte updates a second, saw %d in %.2f s"), ByteUpdates, Seconds),
		        ByteUpdates <= static_cast<int32>(4.0 * Seconds) + 2
		    );
		    Test.TestTrue(*FString::Printf(TEXT("Slow Get: bytes are reported while downloading, saw %d updates"), ByteUpdates), ByteUpdates >= 2);
	    },
	    30.0
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSecondGetUsesTheRecordTest, "ArtifactDownloader.SecondGetUsesTheRecord", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSecondGetUsesTheRecordTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("SecondGet"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	Run->Get(TEXT("First Get"), Run->MakeGet(ItemA, TEXT("1.0.0")), EArtifactOutcome::Ok);
	Run->ClearRequests();
	Run->Get(
	    TEXT("Second Get"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.0.0"));
		    Run->ExpectRequests(Call.Name, nullptr, TEXT(""));
		    Run->Test.TestEqual(TEXT("Second Get: straight to Done"), Call.StateOrder(), FString(TEXT("Done")));
		    Run->Test.TestTrue(TEXT("Second Get: at once"), Call.CompletedAt - Call.StartedAt < 2.0);
	    }
	);

	// An exact version on disk needs no sign-in either.
	Run->Then(
	    TEXT("Sign out"),
	    [Run]()
	    {
		    Run->Account.bCanSignIn = true;
		    Run->Account.SetSignedIn(false);
	    }
	);
	Run->Get(
	    TEXT("Signed out"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, nullptr, TEXT(""));
		    Run->Test.TestEqual(TEXT("Signed out: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactRangeGetsServicePickTest, "ArtifactDownloader.RangeGetsServicePick", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactRangeGetsServicePickTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// A wait long enough to change the mock's pick during it.
	UE::ArtifactDownloader::FArtifactLimits Limits = QuickLimits();
	Limits.BackoffFirstSeconds = 3.f;
	Limits.BackoffMaxSeconds = 3.f;
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Range"), Limits);
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	Run->Get(
	    TEXT("Range"),
	    Run->MakeGet(ItemA, TEXT("^1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.2.1"));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.2.1"), LiveSize);
		    Run->Test.TestTrue(TEXT("Range: Version is empty until the service picks"), !Call.Progress.IsEmpty() && Call.Progress[0].Version.IsEmpty());
		    for (const FArtifactProgress& Entry : Call.Progress)
		    {
			    Run->Test.TestTrue(TEXT("Range: progress shows the pick or nothing"), Entry.Version.IsEmpty() || Entry.Version == TEXT("1.2.1"));
		    }
		    if (Run->Test.TestTrue(TEXT("Range: progress was reported"), !Call.Progress.IsEmpty()))
		    {
			    Run->Test.TestEqual(TEXT("Range: Version at the end"), Call.Progress.Last().Version, FString(TEXT("1.2.1")));
		    }
	    }
	);

	// The pick is on disk: the service is asked, nothing is downloaded.
	Run->ClearRequests();
	Run->Get(
	    TEXT("Range again"),
	    Run->MakeGet(ItemA, TEXT("^1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.2.1"));
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200"));
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
		    Run->Test.TestFalse(TEXT("Range again: no download"), Call.SawState(EArtifactDownloaderState::Downloading));
	    }
	);

	// The pick holds across a retry, even when the service would now pick another version.
	const FString SecondTarget = Run->Folder.Folder / TEXT("Held.bin");
	Run->SetConfig(MockConfig(FString::Printf(TEXT("{'call':'storage','dropAt':%lld,'times':1}"), DropAt)));
	const TSharedRef<FGetCall> Held = Run->StartGet(TEXT("Range with a drop"), Run->MakeGet(ItemA, TEXT("^1.0.0"), SecondTarget));
	Run->When(
	    TEXT("Wait for the retry wait"),
	    [Held]()
	    {
		    return Held->SawState(EArtifactDownloaderState::WaitingToRetry) || Held->IsDone();
	    },
	    [Run]()
	    {
		    if (!Run->Mock.SetConfigJson(MockConfig(FString(), FString(), TEXT("1.1.0"))))
		    {
			    Run->Fail(TEXT("The mock server refused the config."));
		    }
	    }
	);
	Run->Await(
	    Held,
	    EArtifactOutcome::Ok,
	    [Run, SecondTarget](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.2.1"));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.2.1"), LiveSize, SecondTarget);
		    Run->Test.TestEqual(TEXT("Range with a drop: two attempts"), Call.MaxAttempt(), 2);
		    for (const FArtifactProgress& Entry : Call.Progress)
		    {
			    Run->Test.TestTrue(TEXT("Range with a drop: the pick never changes"), Entry.Version.IsEmpty() || Entry.Version == TEXT("1.2.1"));
		    }
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("Range with a drop"), ItemA, TEXT("1.2.1"), SecondTarget);

	// Nothing fits the range.
	Run->Get(
	    TEXT("Range that fits nothing"),
	    Run->MakeGet(ItemA, TEXT("^9.0.0"), Run->Folder.Folder / TEXT("None.bin")),
	    EArtifactOutcome::NotFound,
	    [Run](const FGetCall& Call)
	    {
		    Run->Test.TestFalse(TEXT("Range that fits nothing: nothing written"), FPaths::FileExists(Run->Folder.Folder / TEXT("None.bin")));
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactRangeOfflineAsksTheServiceTest,
    "ArtifactDownloader.RangeOfflineAsksTheService",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactRangeOfflineAsksTheServiceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("RangeOffline"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	Run->Get(TEXT("The pick on disk"), Run->MakeGet(ItemA, TEXT("1.2.1")), EArtifactOutcome::Ok);
	const TSharedRef<FDiskState> Before = MakeShared<FDiskState>();
	Run->Then(
	    TEXT("Keep the disk state"),
	    [Run, Before]()
	    {
		    *Before = Run->ReadDisk();
	    }
	);
	Run->StopMock();

	// A range is never answered from the disk alone.
	Run->Get(
	    TEXT("Range with no service"),
	    Run->MakeGet(ItemA, TEXT("^1.0.0")),
	    EArtifactOutcome::Offline,
	    [Run, Before](const FGetCall& Call)
	    {
		    Run->Test.TestTrue(TEXT("Range with no service: the file and record are as before"), Run->ReadDisk() == *Before);
	    }
	);

	// The exact version still is.
	Run->Get(
	    TEXT("Exact with no service"),
	    Run->MakeGet(ItemA, TEXT("1.2.1")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.2.1"));
	    }
	);
	Run->Finish();
	return true;
}

// Drops, retries and resume

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactResumesAfterDropTest, "ArtifactDownloader.ResumesAfterDrop", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactResumesAfterDropTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	UE::ArtifactDownloader::FArtifactLimits Limits = QuickLimits();
	Limits.BackoffFirstSeconds = 1.f;
	Limits.BackoffMaxSeconds = 4.f;
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("ResumesAfterDrop"), Limits);
	if (!Run->Start(MockConfig(FString::Printf(TEXT("{'call':'storage','dropAt':%lld,'times':1}"), DropAt))))
	{
		return false;
	}

	Run->Get(
	    TEXT("Dropped half way"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    CheckOkVersion(*Run, Call, TEXT("1.0.0"));
		    Test.TestEqual(TEXT("Dropped half way: Attempt goes to 2"), Call.MaxAttempt(), 2);
		    Test.TestTrue(TEXT("Dropped half way: BytesDone carries on, it never goes down"), BytesOnlyRise(Call));
		    Test.TestEqual(TEXT("Dropped half way: BytesDone ends at the file's size"), Call.BytesDone(), FileSize);
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200 206"));
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200 200"));

		    // The wait is the page's first value, cut by the jitter.
		    const int32 WaitIndex = Call.FirstIndexOf(EArtifactDownloaderState::WaitingToRetry);
		    if (Test.TestTrue(TEXT("Dropped half way: the Get waited to retry"), WaitIndex != INDEX_NONE))
		    {
			    const FArtifactProgress& Wait = Call.Progress[WaitIndex];
			    Test.TestTrue(
			        *FString::Printf(TEXT("Dropped half way: RetryInSeconds is 0.8 to 1.0 s, saw %.3f"), Wait.RetryInSeconds),
			        IsJitteredWait(Wait.RetryInSeconds, 1.f)
			    );
			    Test.TestTrue(
			        *FString::Printf(TEXT("Dropped half way: bytes are kept through the wait, saw %lld"), Wait.BytesDone),
			        Wait.BytesDone > 0 && Wait.BytesDone <= DropAt
			    );
			    Test.TestEqual(TEXT("Dropped half way: Attempt is 1 during the wait"), Wait.Attempt, 1);
		    }
		    bool bSecondAttemptDownloaded = false;
		    for (const FArtifactProgress& Entry : Call.Progress)
		    {
			    if (Entry.State != EArtifactDownloaderState::WaitingToRetry)
			    {
				    Test.TestTrue(TEXT("Dropped half way: RetryInSeconds is set only in WaitingToRetry"), Entry.RetryInSeconds == 0.f);
			    }
			    if (Entry.Attempt == 2 && Entry.State == EArtifactDownloaderState::Downloading)
			    {
				    bSecondAttemptDownloaded = true;
				    Test.TestTrue(TEXT("Dropped half way: the second attempt starts from the part"), Entry.BytesDone > 0);
			    }
		    }
		    Test.TestTrue(TEXT("Dropped half way: the second attempt was seen downloading"), bSecondAttemptDownloaded);
		    Test.TestFalse(TEXT("Dropped half way: no part file remains"), Run->HasAnyPart());
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("Dropped half way"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactResumesInNextGetTest, "ArtifactDownloader.ResumesInNextGet", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactResumesInNextGetTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("ResumesInNextGet"));
	if (!Run->Start(MockConfig(TEXT("{'call':'storage','bytesPerSecond':100000}"))))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	const TSharedRef<FGetCall> First = Run->StartGet(TEXT("First Get"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<int32> Callbacks = MakeShared<int32>(0);
	Run->When(
	    TEXT("Cancel half way"),
	    [First]()
	    {
		    return First->IsDone() || (First->IsIn(EArtifactDownloaderState::Downloading) && First->BytesDone() >= DropAt / 2);
	    },
	    [Run, First, Callbacks]()
	    {
		    Run->Test.TestFalse(TEXT("First Get: still running at the cancel"), First->IsDone());
		    First->Handle->Cancel();
		    *Callbacks = First->Callbacks();
	    }
	);
	Run->CheckNoCallbackSince(First, Callbacks);

	const TSharedRef<int64> PartAtCancel = MakeShared<int64>(0);
	Run->Then(
	    TEXT("Read the part"),
	    [Run, PartAtCancel]()
	    {
		    *PartAtCancel = Run->PartSize(ItemA, TEXT("1.0.0"));
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("After the cancel: the part has some bytes, not all, saw %lld"), *PartAtCancel),
		        *PartAtCancel > 0 && *PartAtCancel < FileSize
		    );
		    Run->Test.TestFalse(TEXT("After the cancel: no target"), FPaths::FileExists(Run->Folder.Target));
	    }
	);

	Run->SetConfig(MockConfig());
	Run->Get(
	    TEXT("Second Get"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run, PartAtCancel](const FGetCall& Call)
	    {
		    // A 206 is a resume: the stream did not start from 0.
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("206"));
		    const int32 DownloadIndex = Call.FirstIndexOf(EArtifactDownloaderState::Downloading);
		    if (Run->Test.TestTrue(TEXT("Second Get: it downloads"), DownloadIndex != INDEX_NONE))
		    {
			    Run->Test.TestTrue(
			        *FString::Printf(TEXT("Second Get: BytesDone starts from the part, saw %lld"), Call.Progress[DownloadIndex].BytesDone),
			        Call.Progress[DownloadIndex].BytesDone >= *PartAtCancel
			    );
		    }
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.0.0"), FileSize);
	    }
	);
	Run->CheckTargetHash(TEXT("Second Get"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactShortPartRestartsOnceTest, "ArtifactDownloader.ShortPartRestartsOnce", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactShortPartRestartsOnceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("ShortPart"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	// Storage answers 416 to the resume, once.
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);
	Run->SetConfig(MockConfig(TEXT("{'call':'storage','status':416,'times':1}")));
	Run->Get(
	    TEXT("416 once"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    // The second request has no Range header, so the mock answers 200: the part was deleted.
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("416 200"));
		    Run->Test.TestFalse(TEXT("416 once: no wait before the restart"), Call.SawState(EArtifactDownloaderState::WaitingToRetry));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.0.0"), FileSize);
	    }
	);
	Run->CheckTargetHash(TEXT("416 once"), ItemA, TEXT("1.0.0"));

	// A second 416 in one Get ends it.
	const FString SecondTarget = Run->Folder.Folder / TEXT("Twice.bin");
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes, SecondTarget);
	Run->SetConfig(MockConfig(TEXT("{'call':'storage','status':416}")));
	Run->Get(
	    TEXT("416 twice"),
	    Run->MakeGet(ItemA, TEXT("1.0.0"), SecondTarget),
	    EArtifactOutcome::ServiceError,
	    [Run, SecondTarget](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("416 416"));
		    Run->Test.TestEqual(TEXT("416 twice: Detail is the storage status"), Call.Outcome->Detail, FString(TEXT("Storage HTTP 416")));
		    Run->Test.TestFalse(TEXT("416 twice: no target"), FPaths::FileExists(SecondTarget));
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactRidesOutServiceBlipsTest, "ArtifactDownloader.RidesOutServiceBlips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactRidesOutServiceBlipsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// The real retry count. The waits after the 500s are the HTTP module's backoff.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Blips"), QuickLimits(3));
	const FString Faults = FString::Printf(
	    TEXT("{'call':'download-info','id':'%s','status':500,'times':2},{'call':'download-info','id':'%s','status':503,'retryAfter':2,'times':1}"), ItemA, ItemA
	);
	if (!Run->Start(MockConfig(Faults)))
	{
		return false;
	}

	Run->Get(
	    TEXT("Two 500s and a 503"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("500 500 503 200"));
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200"));
		    Test.TestEqual(
		        TEXT("Blips: FetchingLink all through the waits"), Call.StateOrder(), FString(TEXT("FetchingLink Downloading Verifying Finishing Done"))
		    );
		    Test.TestEqual(TEXT("Blips: one download attempt"), Call.MaxAttempt(), 1);

		    // The Retry-After alone is 2 s.
		    const int32 DownloadIndex = Call.FirstIndexOf(EArtifactDownloaderState::Downloading);
		    if (DownloadIndex != INDEX_NONE)
		    {
			    const double Waited = Call.ProgressTimes[DownloadIndex] - Call.StartedAt;
			    Test.TestTrue(*FString::Printf(TEXT("Blips: the Get waited for the service, %.2f s"), Waited), Waited >= 2.0);
		    }
	    },
	    60.0
	);
	Run->CheckTargetHash(TEXT("Blips"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactGivesUpOnEndlessDropsTest, "ArtifactDownloader.GivesUpOnEndlessDrops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactGivesUpOnEndlessDropsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// Three attempts with no new furthest byte, waits of 0.2 to 0.5 s.
	const UE::ArtifactDownloader::FArtifactLimits Limits = QuickLimits();
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("EndlessDrops"), Limits);
	if (!Run->Start(MockConfig(FString::Printf(TEXT("{'call':'storage','dropAt':%lld}"), DropAt))))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	Run->Get(
	    TEXT("Dropped every time"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::NetworkFailed,
	    [Run, Limits](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    const int64 PartSize = Run->PartSize(ItemA, TEXT("1.0.0"));
		    Test.TestTrue(*FString::Printf(TEXT("Dropped every time: the part is kept, %lld bytes"), PartSize), PartSize > 0 && PartSize <= DropAt);
		    Test.TestFalse(TEXT("Dropped every time: no target"), FPaths::FileExists(Run->Folder.Target));
		    Test.TestFalse(TEXT("Dropped every time: no record"), FPaths::FileExists(FArtifactLocalStore::RecordPath(Run->Folder.Target)));
		    Test.TestTrue(TEXT("Dropped every time: BytesDone never goes down"), BytesOnlyRise(Call));

		    // The first attempt moves bytes. Then the limit's worth of attempts move none.
		    Test.TestTrue(
		        *FString::Printf(TEXT("Dropped every time: gave up after the attempt limit, at attempt %d"), Call.MaxAttempt()),
		        Call.MaxAttempt() > Limits.AttemptsWithoutProgress
		    );
		    int32 Waits = 0;
		    for (const FArtifactProgress& Entry : Call.Progress)
		    {
			    if (Entry.State == EArtifactDownloaderState::WaitingToRetry)
			    {
				    ++Waits;
				    Test.TestTrue(
				        *FString::Printf(TEXT("Dropped every time: each wait is within the backoff, saw %.3f s"), Entry.RetryInSeconds),
				        Entry.RetryInSeconds >= Limits.BackoffFirstSeconds * 0.8f - 0.01f && Entry.RetryInSeconds <= Limits.BackoffMaxSeconds + 0.01f
				    );
			    }
		    }
		    Test.TestEqual(TEXT("Dropped every time: one wait before each attempt after the first"), Waits, Call.MaxAttempt() - 1);
	    },
	    60.0
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactNoServiceIsOfflineTest, "ArtifactDownloader.NoServiceIsOffline", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactNoServiceIsOfflineTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("NoService"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->StopMock();
	Run->Get(
	    TEXT("No service"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Offline,
	    [Run](const FGetCall& Call)
	    {
		    Run->Test.TestEqual(TEXT("No service: nothing written"), Run->CountFiles(), 0);
		    Run->Test.TestFalse(TEXT("No service: no download"), Call.SawState(EArtifactDownloaderState::Downloading));
	    }
	);
	Run->Finish();
	return true;
}

// Each failure outcome

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactNoTokenIsNotSignedInTest, "ArtifactDownloader.NoTokenIsNotSignedIn", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactNoTokenIsNotSignedInTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// The host says signed in, but there is no token.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("NoToken"));
	if (!Run->Start(MockConfig(), EGetTestHost::SignedIn, FString()))
	{
		return false;
	}
	Run->Get(
	    TEXT("No token"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::NotSignedIn,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, nullptr, TEXT(""));
		    Run->Test.TestEqual(TEXT("No token: nothing written"), Run->CountFiles(), 0);
		    Run->Test.TestEqual(TEXT("No token: straight to Done"), Call.StateOrder(), FString(TEXT("Done")));

		    // Signed in at the host: no sign-in prompt.
		    Run->Test.TestEqual(
		        TEXT("No token: Message says the sign-in may have expired"), Call.Outcome->Message.ToString(), FString(SignInExpiredMessage)
		    );
		    Run->Test.TestEqual(TEXT("No token: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactExpiredTokenIsNotSignedInTest, "ArtifactDownloader.ExpiredTokenIsNotSignedIn", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactExpiredTokenIsNotSignedInTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("ExpiredToken"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);

	// On the first call of a Get, then on the link call.
	const TCHAR* const Calls[] = { TEXT("item"), TEXT("download-info") };
	for (const TCHAR* const Call : Calls)
	{
		const FString Name = FString::Printf(TEXT("401 on %s"), Call);
		Run->SetConfig(MockConfig(FString::Printf(TEXT("{'call':'%s','status':401,'detail':'Token expired.'}"), Call)));
		Run->Get(
		    Name,
		    Run->MakeGet(ItemA, TEXT("1.0.0")),
		    EArtifactOutcome::NotSignedIn,
		    [Run, Name, Call](const FGetCall& Done)
		    {
			    CheckFillerKept(*Run, Name);
			    Run->ExpectRequests(Name, TEXT("storage"), TEXT(""));

			    // With a host account the call is not tried again without the token.
			    Run->ExpectRequests(Name, Call, TEXT("401"));
			    Run->ExpectToken(Name, true);
			    Run->Test.TestTrue(TEXT("401: Detail holds the status"), Done.Outcome->Detail.Contains(TEXT("HTTP 401")));
			    Run->Test.TestEqual(
			        TEXT("401: Message says the sign-in may have expired"), Done.Outcome->Message.ToString(), FString(SignInExpiredMessage)
			    );
			    Run->Test.TestEqual(TEXT("401: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
			    Run->Test.TestFalse(TEXT("401: no target"), FPaths::FileExists(Run->Folder.Target));
		    }
		);
	}
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactForbiddenIsRefusedTest, "ArtifactDownloader.ForbiddenIsRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactForbiddenIsRefusedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Forbidden"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);

	// A sentence and no code, then 451, then a sentence with a code.
	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* Fault;
		const TCHAR* Detail;
	};
	const FCase Cases[] = {
		{ TEXT("403 with no code"), TEXT("'status':403"),                             TEXT("HTTP 403: ")                     },
		{ TEXT("451"),              TEXT("'status':451"),                             TEXT("HTTP 451: ")                     },
		{ TEXT("403 with a code"),  TEXT("'status':403,'code':'country_restricted'"), TEXT("HTTP 403, country_restricted: ") },
	};
	for (const FCase& Case : Cases)
	{
		const FString Name = Case.Name;
		const FString Detail = FString(Case.Detail) + RefusedSentence;
		Run->SetConfig(MockConfig(FString::Printf(TEXT("{'call':'download-info',%s,'detail':'%s'}"), Case.Fault, RefusedSentence)));
		Run->Get(
		    Name,
		    Run->MakeGet(ItemA, TEXT("1.0.0")),
		    EArtifactOutcome::Refused,
		    [Run, Name, Detail](const FGetCall& Call)
		    {
			    Run->Test.TestEqual(*(Name + TEXT(": Message is the service's sentence")), Call.Outcome->Message.ToString(), FString(RefusedSentence));
			    Run->Test.TestEqual(*(Name + TEXT(": Detail is the status, the code and the sentence")), Call.Outcome->Detail, Detail);
			    CheckFillerKept(*Run, Name);
			    Run->ExpectRequests(Name, TEXT("storage"), TEXT(""));
		    }
		);
	}
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactMissingAgreementIsLicenseRequiredTest,
    "ArtifactDownloader.MissingAgreementIsLicenseRequired",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactMissingAgreementIsLicenseRequiredTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("MissingAgreement"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	// The one missing agreement, at its current version, with its text.
	const auto CheckEulaListed = [Run](const FGetCall& Call)
	{
		FAutomationTestBase& Test = Run->Test;
		if (Test.TestEqual(*(Call.Name + TEXT(": one agreement listed")), Call.Outcome->Agreements.Num(), 1))
		{
			const FArtifactAgreement& Agreement = Call.Outcome->Agreements[0];
			Test.TestEqual(*(Call.Name + TEXT(": the agreement's id")), Agreement.Id, FString(TEXT("eula")));
			Test.TestEqual(*(Call.Name + TEXT(": the agreement's current version")), Agreement.Version, EulaVersion);
			Test.TestEqual(*(Call.Name + TEXT(": the agreement's text")), Agreement.Text, FString(EulaText));
		}
		Run->ExpectRequests(Call.Name, TEXT("agreement-accept"), TEXT(""));
		Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
		Test.TestEqual(*(Call.Name + TEXT(": nothing on disk")), Run->CountFiles(), 0);
	};

	Run->Get(
	    TEXT("Not accepted"),
	    Run->MakeGet(ItemLicensed, TEXT("1.0.0")),
	    EArtifactOutcome::LicenseRequired,
	    [Run, CheckEulaListed](const FGetCall& Call)
	    {
		    CheckEulaListed(Call);

		    // Before any link is fetched.
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT(""));
	    }
	);

	// The service holds an older version.
	Run->SetConfig(MockConfig(FString(), TEXT("'eula':1")));
	Run->Get(
	    TEXT("Accepted at an older version"),
	    Run->MakeGet(ItemLicensed, TEXT("1.0.0")),
	    EArtifactOutcome::LicenseRequired,
	    [Run, CheckEulaListed](const FGetCall& Call)
	    {
		    CheckEulaListed(Call);
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT(""));
	    }
	);

	// The caller passes an older version: it is not sent on as an acceptance.
	FArtifactGetRequest OldAcceptance = Run->MakeGet(ItemLicensed, TEXT("1.0.0"));
	OldAcceptance.AcceptedAgreements.Add(MakeAccepted(TEXT("eula"), EulaVersion - 1));
	Run->SetConfig(MockConfig());
	Run->Get(
	    TEXT("The caller accepted an older version"),
	    OldAcceptance,
	    EArtifactOutcome::LicenseRequired,
	    [Run, CheckEulaListed](const FGetCall& Call)
	    {
		    CheckEulaListed(Call);
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT(""));
	    }
	);

	// The acceptance goes away while the check's reply is on its way.
	// The check says accepted, then download-info refuses.
	Run->SetConfig(MockConfig(TEXT("{'call':'agreement-check','id':'eula','delay':1.5,'times':1}"), FString::Printf(TEXT("'eula':%d"), EulaVersion)));
	const TSharedRef<FGetCall> Raced = Run->StartGet(TEXT("Refused at the link"), Run->MakeGet(ItemLicensed, TEXT("1.0.0")));
	Run->When(
	    TEXT("Wait for the agreement check"),
	    [Run, Raced]()
	    {
		    return Raced->IsDone() || Run->Requests(TEXT("agreement-check")).Num() > 0;
	    },
	    [Run]()
	    {
		    // The request log is kept: a new config does not clear it.
		    if (!Run->Mock.SetConfigJson(MockConfig()))
		    {
			    Run->Fail(TEXT("The mock server refused the config."));
		    }
	    }
	);
	Run->Await(
	    Raced,
	    EArtifactOutcome::LicenseRequired,
	    [Run, CheckEulaListed](const FGetCall& Call)
	    {
		    CheckEulaListed(Call);
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("403"));
		    Run->Test.TestTrue(TEXT("Refused at the link: Detail holds the service's code"), Call.Outcome->Detail.Contains(TEXT("agreement_not_accepted")));
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactAcceptedAgreementDownloadsTest,
    "ArtifactDownloader.AcceptedAgreementDownloads",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactAcceptedAgreementDownloadsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("AcceptedAgreement"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	// The user accepted it just now. The service does not have it yet.
	FArtifactGetRequest Accepted = Run->MakeGet(ItemLicensed, TEXT("1.0.0"));
	Accepted.AcceptedAgreements.Add(MakeAccepted(TEXT("eula"), EulaVersion));
	Run->Get(
	    TEXT("Accepted by the caller"),
	    Accepted,
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.0.0"));
		    Run->ExpectRequests(Call.Name, TEXT("agreement-accept"), TEXT("204"));
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200"));
		    Run->CheckRecord(Call.Name, ItemLicensed, TEXT("1.0.0"), FileSize);
	    }
	);

	// The service already has it: nothing is sent again.
	const FString SecondTarget = Run->Folder.Folder / TEXT("Second.bin");
	Accepted.TargetPath = SecondTarget;
	Run->SetConfig(MockConfig(FString(), FString::Printf(TEXT("'eula':%d"), EulaVersion)));
	Run->Get(
	    TEXT("Already accepted on the service"),
	    Accepted,
	    EArtifactOutcome::Ok,
	    [Run, SecondTarget](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("agreement-accept"), TEXT(""));
		    Run->CheckRecord(Call.Name, ItemLicensed, TEXT("1.0.0"), FileSize, SecondTarget);
	    }
	);

	// Accepted on the service and no list from the caller.
	Run->Get(
	    TEXT("Accepted on the service only"),
	    Run->MakeGet(ItemLicensed, TEXT("1.1.0"), Run->Folder.Folder / TEXT("Third.bin")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("agreement-accept"), TEXT(""));
	    }
	);

	// Two agreements: one on the service, one from the caller. Only the second is sent, once.
	FArtifactGetRequest Two = Run->MakeGet(ItemTwoAgreements, TEXT("1.0.0"), Run->Folder.Folder / TEXT("Two.bin"));
	Two.AcceptedAgreements.Add(MakeAccepted(TEXT("eula"), EulaVersion));
	Two.AcceptedAgreements.Add(MakeAccepted(TEXT("terms"), TermsVersion));
	Run->ClearRequests();
	Run->Get(
	    TEXT("Two agreements"),
	    Two,
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    const TArray<FArtifactMockRequest> Accepts = Run->Requests(TEXT("agreement-accept"));
		    if (Run->Test.TestEqual(TEXT("Two agreements: one accept call"), Accepts.Num(), 1))
		    {
			    Run->Test.TestEqual(TEXT("Two agreements: the accept is for the one the service did not have"), Accepts[0].Id, FString(TEXT("terms")));
		    }
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactAnonymousAgreementTest, "ArtifactDownloader.AnonymousAgreement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactAnonymousAgreementTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// No host account: the service keeps no accept, so the caller's goes with each link call.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("AnonymousAgreement"));
	if (!Run->Start(MockConfig(), EGetTestHost::None))
	{
		return false;
	}

	// The agreement at its current version, with its text. Check and accept need a token and are not called.
	const auto CheckEulaListed = [Run](const FGetCall& Call)
	{
		FAutomationTestBase& Test = Run->Test;
		if (Test.TestEqual(*(Call.Name + TEXT(": one agreement listed")), Call.Outcome->Agreements.Num(), 1))
		{
			const FArtifactAgreement& Agreement = Call.Outcome->Agreements[0];
			Test.TestEqual(*(Call.Name + TEXT(": the agreement's id")), Agreement.Id, FString(TEXT("eula")));
			Test.TestEqual(*(Call.Name + TEXT(": the agreement's current version")), Agreement.Version, EulaVersion);
			Test.TestEqual(*(Call.Name + TEXT(": the agreement's text")), Agreement.Text, FString(EulaText));
		}
		Run->ExpectToken(Call.Name, false);
		Run->ExpectRequests(Call.Name, TEXT("agreement-check"), TEXT(""));
		Run->ExpectRequests(Call.Name, TEXT("agreement-accept"), TEXT(""));
		Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
	};

	Run->Get(
	    TEXT("Not accepted"),
	    Run->MakeGet(ItemLicensed, TEXT("1.0.0")),
	    EArtifactOutcome::LicenseRequired,
	    [Run, CheckEulaListed](const FGetCall& Call)
	    {
		    CheckEulaListed(Call);

		    // Before any link is fetched.
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT(""));
		    Run->Test.TestEqual(TEXT("Not accepted: nothing on disk"), Run->CountFiles(), 0);
	    }
	);

	// An older version does not count.
	FArtifactGetRequest OldAcceptance = Run->MakeGet(ItemLicensed, TEXT("1.0.0"));
	OldAcceptance.AcceptedAgreements.Add(MakeAccepted(TEXT("eula"), EulaVersion - 1));
	Run->ClearRequests();
	Run->Get(
	    TEXT("The caller accepted an older version"),
	    OldAcceptance,
	    EArtifactOutcome::LicenseRequired,
	    [Run, CheckEulaListed](const FGetCall& Call)
	    {
		    CheckEulaListed(Call);
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT(""));
	    }
	);

	// A Query lists it too: nothing is accepted for an anonymous caller.
	Run->ClearRequests();
	Run->Query(
	    TEXT("A Query"),
	    ItemLicensed,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestEqual(TEXT("A Query: one agreement to accept"), Result.Agreements.Num(), 1);
		    Run->ExpectToken(TEXT("A Query"), false);
		    Run->ExpectRequests(TEXT("A Query"), TEXT("agreement-check"), TEXT(""));
	    }
	);

	// The current version: the mock gives a link only when the link call lists it.
	FArtifactGetRequest Accepted = Run->MakeGet(ItemLicensed, TEXT("1.0.0"));
	Accepted.AcceptedAgreements.Add(MakeAccepted(TEXT("eula"), EulaVersion));
	Run->ClearRequests();
	Run->Get(
	    TEXT("Accepted by the caller"),
	    Accepted,
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.0.0"));
		    Run->ExpectToken(Call.Name, false);
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200"));
		    Run->ExpectRequests(Call.Name, TEXT("agreement-accept"), TEXT(""));
		    Run->CheckRecord(Call.Name, ItemLicensed, TEXT("1.0.0"), FileSize);
		    Run->Test.TestEqual(TEXT("Accepted by the caller: the token is never read"), Run->TokenReads, 0);
	    }
	);

	// The link call refuses all the same. The item is not read again. The caller's accept is current, so the list is empty.
	Accepted.TargetPath = Run->Folder.Folder / TEXT("Second.bin");
	Run->SetConfig(MockConfig(TEXT("{'call':'download-info','status':403,'code':'agreement_not_accepted','detail':'Accept the agreement.'}")));
	Run->Get(
	    TEXT("Refused at the link"),
	    Accepted,
	    EArtifactOutcome::LicenseRequired,
	    [Run](const FGetCall& Call)
	    {
		    Run->Test.TestEqual(TEXT("Refused at the link: no agreement listed"), Call.Outcome->Agreements.Num(), 0);
		    Run->ExpectToken(Call.Name, false);
		    Run->ExpectRequests(Call.Name, TEXT("item"), TEXT("200"));
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("403"));
	    }
	);

	// Two accepted, and 'terms' gets a new version while its reply is on its way. Only 'terms' is listed.
	const FString NewTerms = MockConfig().Replace(
	    *FString::Printf(TEXT("\"terms\":{\"version\":%d"), TermsVersion), *FString::Printf(TEXT("\"terms\":{\"version\":%d"), TermsVersion + 1)
	);
	TestNotEqual(TEXT("One changed: the config has the new version of 'terms'"), NewTerms, MockConfig());
	FArtifactGetRequest Two = Run->MakeGet(ItemTwoAgreements, TEXT("1.0.0"), Run->Folder.Folder / TEXT("Two.bin"));
	Two.AcceptedAgreements.Add(MakeAccepted(TEXT("eula"), EulaVersion));
	Two.AcceptedAgreements.Add(MakeAccepted(TEXT("terms"), TermsVersion));
	Run->SetConfig(MockConfig(TEXT("{'call':'agreement','id':'terms','delay':1.5,'times':1}")));
	const TSharedRef<FGetCall> Changed = Run->StartGet(TEXT("One changed"), Two);
	Run->When(
	    TEXT("Wait for the call for 'terms'"),
	    [Run, Changed]()
	    {
		    return Changed->IsDone()
		        || Run->Requests(TEXT("agreement")).ContainsByPredicate(
		            [](const FArtifactMockRequest& Request)
		            {
			            return Request.Id == TEXT("terms");
		            }
		        );
	    },
	    [Run, NewTerms]()
	    {
		    // The request log is kept: a new config does not clear it.
		    if (!Run->Mock.SetConfigJson(NewTerms))
		    {
			    Run->Fail(TEXT("The mock server refused the config."));
		    }
	    }
	);
	Run->Await(
	    Changed,
	    EArtifactOutcome::LicenseRequired,
	    [Run](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (Test.TestEqual(TEXT("One changed: one agreement listed"), Call.Outcome->Agreements.Num(), 1))
		    {
			    const FArtifactAgreement& Agreement = Call.Outcome->Agreements[0];
			    Test.TestEqual(TEXT("One changed: the agreement's id"), Agreement.Id, FString(TEXT("terms")));
			    Test.TestEqual(TEXT("One changed: the agreement's new version"), Agreement.Version, TermsVersion + 1);
		    }
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("403"));
		    Run->ExpectToken(Call.Name, false);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactAnonymousNotFoundDeletesPartTest,
    "ArtifactDownloader.AnonymousNotFoundDeletesPart",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactAnonymousNotFoundDeletesPartTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("AnonymousNotFound"));
	if (!Run->Start(MockConfig(), EGetTestHost::None))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);

	// Anonymous treats a 404 as gone, as signed in does.
	Run->SetConfig(MockConfig(TEXT("{'call':'download-info','status':404,'detail':'Not found.'}")));
	Run->Get(
	    TEXT("404 on download-info"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::NotFound,
	    [Run](const FGetCall& Done)
	    {
		    Run->Test.TestFalse(TEXT("404 on download-info: every part is deleted"), Run->HasAnyPart());
		    Run->ExpectToken(TEXT("404 on download-info"), false);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactUnknownItemIsNotFoundTest, "ArtifactDownloader.UnknownItemIsNotFound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactUnknownItemIsNotFoundTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("UnknownItem"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	const auto CheckNothingWritten = [Run](const FGetCall& Call)
	{
		Run->Test.TestEqual(*(Call.Name + TEXT(": nothing written")), Run->CountFiles(), 0);
		Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
		Run->Test.TestTrue(*(Call.Name + TEXT(": Detail holds the status")), Call.Outcome->Detail.Contains(TEXT("HTTP 404")));
	};
	Run->Get(TEXT("An item the service does not have"), Run->MakeGet(TEXT("no-such-item"), TEXT("1.0.0")), EArtifactOutcome::NotFound, CheckNothingWritten);
	Run->Get(TEXT("A version the service does not list"), Run->MakeGet(ItemA, TEXT("9.9.9")), EArtifactOutcome::NotFound, CheckNothingWritten);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactGoneItemDeletesPartTest, "ArtifactDownloader.GoneItemDeletesPart", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactGoneItemDeletesPartTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// One retry: a 404 on the link call is tried again while a part is on disk.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("GoneItem"), QuickLimits(1));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->LearnFile(ItemA, TEXT("1.1.0"));

	// Parts of two versions next to the target: both go.
	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* Call;
		int32 Status;
		const TCHAR* Statuses;
	};
	const FCase Cases[] = {
		{ TEXT("404 on the link call"), TEXT("download-info"), 404, TEXT("404 404") },
		{ TEXT("410 on the link call"), TEXT("download-info"), 410, TEXT("410")     },
		{ TEXT("404 on item info"),     TEXT("item"),          404, TEXT("404")     },
	};
	for (const FCase& Case : Cases)
	{
		const FString Name = Case.Name;
		const FString CallName = Case.Call;
		const FString Statuses = Case.Statuses;
		Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);
		Run->WritePart(ItemA, TEXT("1.1.0"), FillerBytes);
		Run->SetConfig(MockConfig(FString::Printf(TEXT("{'call':'%s','status':%d,'detail':'Not found.','retryAfter':1}"), Case.Call, Case.Status)));
		Run->Get(
		    Name,
		    Run->MakeGet(ItemA, TEXT("1.0.0")),
		    EArtifactOutcome::NotFound,
		    [Run, Name, CallName, Statuses](const FGetCall& Call)
		    {
			    Run->Test.TestFalse(*(Name + TEXT(": every part is deleted")), Run->HasAnyPart());
			    Run->ExpectRequests(Name, *CallName, Statuses);
			    Run->ExpectRequests(Name, TEXT("storage"), TEXT(""));
		    }
		);
	}

	// Switched off for now: NotFound, but the part stays.
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);
	Run->SetConfig(MockConfig(TEXT("{'call':'download-info','status':403,'code':'disabled','detail':'Switched off.'}")));
	Run->Get(
	    TEXT("Switched off"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::NotFound,
	    [Run](const FGetCall& Call)
	    {
		    CheckFillerKept(*Run, Call.Name);
	    }
	);

	// A 404 from an agreement call says nothing about the file: NotFound, and the part stays.
	Run->SetConfig(MockConfig());
	Run->LearnFile(ItemLicensed, TEXT("1.0.0"));
	Run->WritePart(ItemLicensed, TEXT("1.0.0"), FillerBytes);
	const TCHAR* const AgreementCalls[] = { TEXT("agreement-check"), TEXT("agreement") };
	for (const TCHAR* const AgreementCall : AgreementCalls)
	{
		const FString Name = FString::Printf(TEXT("404 on %s"), AgreementCall);
		const FString CallName = AgreementCall;
		Run->SetConfig(MockConfig(FString::Printf(TEXT("{'call':'%s','id':'eula','status':404,'detail':'Not found.'}"), AgreementCall)));
		Run->Get(
		    Name,
		    Run->MakeGet(ItemLicensed, TEXT("1.0.0")),
		    EArtifactOutcome::NotFound,
		    [Run, Name, CallName](const FGetCall& Call)
		    {
			    Run->ExpectRequests(Name, *CallName, TEXT("404"));
			    Run->ExpectRequests(Name, TEXT("download-info"), TEXT(""));
			    Run->Test.TestEqual(*(Name + TEXT(": the part is kept as it was")), Run->PartSize(ItemLicensed, TEXT("1.0.0")), FillerBytes);
		    }
		);
	}
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceFailureIsServiceErrorTest,
    "ArtifactDownloader.ServiceFailureIsServiceError",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceFailureIsServiceErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("ServiceFailure"), QuickLimits(1));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);

	// 500 past the one retry. Retry-After keeps the wait short.
	Run->SetConfig(MockConfig(TEXT("{'call':'download-info','status':500,'detail':'Broken.','retryAfter':1}")));
	Run->Get(
	    TEXT("500 past the retries"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::ServiceError,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("500 500"));
		    Run->Test.TestEqual(TEXT("500: Detail is the status and the sentence"), Call.Outcome->Detail, FString(TEXT("HTTP 500: Broken.")));
		    Run->Test.TestTrue(TEXT("500: the Get stays in FetchingLink"), Call.StateOrder() == TEXT("FetchingLink Done"));
		    CheckFillerKept(*Run, Call.Name);
	    },
	    30.0
	);

	// A status and a code the client does not know.
	Run->SetConfig(MockConfig(TEXT("{'call':'download-info','status':418,'code':'teapot','detail':'I am a teapot.'}")));
	Run->Get(
	    TEXT("418 with an unknown code"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::ServiceError,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("418"));
		    Run->Test.TestEqual(TEXT("418: Detail is the status and the sentence"), Call.Outcome->Detail, FString(TEXT("HTTP 418: I am a teapot.")));
		    Run->Test.TestNotEqual(TEXT("418: Message is ADM's own sentence"), Call.Outcome->Message.ToString(), FString(TEXT("I am a teapot.")));
		    CheckFillerKept(*Run, Call.Name);
	    }
	);

	// Storage refuses two brand-new links in a row. A storage 404 is never NotFound.
	const int32 StorageStatuses[] = { 403, 404 };
	for (const int32 Status : StorageStatuses)
	{
		const FString Name = FString::Printf(TEXT("Storage %d twice"), Status);
		Run->SetConfig(MockConfig(FString::Printf(TEXT("{'call':'storage','status':%d}"), Status)));
		Run->Get(
		    Name,
		    Run->MakeGet(ItemA, TEXT("1.0.0")),
		    EArtifactOutcome::ServiceError,
		    [Run, Name, Status](const FGetCall& Call)
		    {
			    Run->ExpectRequests(Name, TEXT("storage"), FString::Printf(TEXT("%d %d"), Status, Status));
			    Run->ExpectRequests(Name, TEXT("download-info"), TEXT("200 200"));
			    Run->Test.TestEqual(
			        *(Name + TEXT(": Detail holds only the storage status")), Call.Outcome->Detail, FString::Printf(TEXT("Storage HTTP %d"), Status)
			    );
			    Run->Test.TestFalse(*(Name + TEXT(": a fresh link at once, no wait")), Call.SawState(EArtifactDownloaderState::WaitingToRetry));
			    CheckFillerKept(*Run, Name);
		    }
		);
	}

	// One refusal is an expired link: a fresh link at once, and the Get goes on.
	Run->WritePart(ItemA, TEXT("1.0.0"), 0);
	Run->SetConfig(MockConfig(TEXT("{'call':'storage','status':403,'times':1}")));
	Run->Get(
	    TEXT("Storage refuses once"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("403 200"));
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200 200"));
		    Run->Test.TestFalse(TEXT("Storage refuses once: no wait"), Call.SawState(EArtifactDownloaderState::WaitingToRetry));
	    }
	);
	Run->CheckTargetHash(TEXT("Storage refuses once"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactWrongBytesAreCorruptTest, "ArtifactDownloader.WrongBytesAreCorrupt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactWrongBytesAreCorruptTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// The job logs each wrong hash as an Error. 0: at least once.
	AddExpectedErrorPlain(TEXT("verify failed"), EAutomationExpectedErrorFlags::Contains, 0);

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("WrongBytes"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	// An older version at the target.
	Run->Get(TEXT("The older version"), Run->MakeGet(ItemA, TEXT("1.1.0")), EArtifactOutcome::Ok);
	const TSharedRef<FDiskState> Before = MakeShared<FDiskState>();
	Run->Then(
	    TEXT("Keep the disk state"),
	    [Run, Before]()
	    {
		    *Before = Run->ReadDisk();
	    }
	);

	// Wrong bytes of the right length, every time.
	Run->SetConfig(MockConfig(TEXT("{'call':'storage','corrupt':true}")));
	Run->Get(
	    TEXT("Wrong bytes"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Corrupt,
	    [Run, Before](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;

		    // One full download again, then the end.
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200 200"));
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200 200"));
		    Test.TestEqual(
		        TEXT("Wrong bytes: verified twice, never Finishing"),
		        Call.StateOrder(),
		        FString(TEXT("FetchingLink Downloading Verifying FetchingLink Downloading Verifying Done"))
		    );
		    Test.TestTrue(TEXT("Wrong bytes: the old file and record are untouched"), Run->ReadDisk() == *Before);
		    Test.TestEqual(TEXT("Wrong bytes: GetLocalVersion is still the old version"), Run->LocalVersion(ItemA).Get(FString()), FString(TEXT("1.1.0")));
		    Test.TestTrue(TEXT("Wrong bytes: the bad part is deleted"), Run->PartSize(ItemA, TEXT("1.0.0")) < 0);
	    },
	    30.0
	);

	// Wrong bytes once: the second download is good.
	Run->SetConfig(MockConfig(TEXT("{'call':'storage','corrupt':true,'times':1}")));
	Run->Get(
	    TEXT("Wrong bytes once"),
	    Run->MakeGet(ItemA, TEXT("1.0.0"), Run->Folder.Folder / TEXT("Once.bin")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200 200"));
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("Wrong bytes once"), ItemA, TEXT("1.0.0"), Run->Folder.Folder / TEXT("Once.bin"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactFolderInTheWayIsNotWritableTest,
    "ArtifactDownloader.FolderInTheWayIsNotWritable",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactFolderInTheWayIsNotWritableTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("FolderInTheWay"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	// Where the target goes, then the record, then the part. Each in a folder of its own.
	const TCHAR* const Places[] = { TEXT("Target"), TEXT("Record"), TEXT("Part") };
	for (const TCHAR* const Place : Places)
	{
		const FString Name = FString::Printf(TEXT("A folder where the %s goes"), Place);
		const FString PlaceName = Place;
		const FString Target = Run->Folder.Folder / Place / TEXT("Model.bin");
		const TSharedRef<FString> InTheWay = MakeShared<FString>();
		Run->Then(
		    TEXT("Make the folder"),
		    [Run, PlaceName, Target, InTheWay]()
		    {
			    if (PlaceName == TEXT("Target"))
			    {
				    *InTheWay = Target;
			    }
			    else if (PlaceName == TEXT("Record"))
			    {
				    *InTheWay = FArtifactLocalStore::RecordPath(Target);
			    }
			    else
			    {
				    *InTheWay = Run->PartPath(ItemA, TEXT("1.0.0"), Target);
			    }
			    if (InTheWay->IsEmpty() || !IFileManager::Get().MakeDirectory(**InTheWay, true))
			    {
				    Run->Fail(TEXT("Could not make the folder."));
			    }
			    Run->Mock.ClearRequests();
		    }
		);
		Run->Get(
		    Name,
		    Run->MakeGet(ItemA, TEXT("1.0.0"), Target),
		    EArtifactOutcome::TargetNotWritable,
		    [Run, Name, PlaceName, InTheWay](const FGetCall& Call)
		    {
			    Run->Test.TestEqual(*(Name + TEXT(": nothing written")), Run->CountFiles(), 0);
			    Run->Test.TestTrue(*(Name + TEXT(": the folder is still there")), IFileManager::Get().DirectoryExists(**InTheWay));
			    Run->ExpectRequests(Name, TEXT("storage"), TEXT(""));
			    if (PlaceName != TEXT("Part"))
			    {
				    // Seen when the record is read, before any network.
				    Run->ExpectRequests(Name, nullptr, TEXT(""));
			    }
		    }
		);
	}
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactOldFileKeptWhenHeldOpenTest, "ArtifactDownloader.OldFileKeptWhenHeldOpen", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactOldFileKeptWhenHeldOpenTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	if (!CanHoldFilesOpen(*this))
	{
		return true;
	}

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("HeldOpen"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->Get(TEXT("The older version"), Run->MakeGet(ItemA, TEXT("1.1.0")), EArtifactOutcome::Ok);

	const TSharedRef<FDiskState> Before = MakeShared<FDiskState>();
	const TSharedRef<TUniquePtr<IFileHandle>> Held = MakeShared<TUniquePtr<IFileHandle>>();
	Run->Then(
	    TEXT("Hold the target open"),
	    [Run, Before, Held]()
	    {
		    *Before = Run->ReadDisk();
		    *Held = HoldOpen(Run->Folder.Target);
		    if (!Held->IsValid())
		    {
			    Run->Fail(TEXT("Could not hold the target open."));
		    }
		    Run->Mock.ClearRequests();
	    }
	);
	Run->Get(
	    TEXT("Target held open"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::TargetInUse,
	    [Run, Before](const FGetCall& Call)
	    {
		    Run->Test.TestTrue(TEXT("Target held open: the old file and record are untouched"), Run->ReadDisk() == *Before);
		    Run->Test.TestEqual(TEXT("Target held open: the verified part stays"), Run->PartSize(ItemA, TEXT("1.0.0")), FileSize);
		    Run->Test.TestTrue(TEXT("Target held open: it got as far as Finishing"), Call.SawState(EArtifactDownloaderState::Finishing));
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200"));
	    }
	);
	Run->Then(
	    TEXT("Let go of the target"),
	    [Run, Held]()
	    {
		    Held->Reset();
		    Run->Mock.ClearRequests();
	    }
	);
	Run->Get(
	    TEXT("Target free again"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    CheckOkVersion(*Run, Call, TEXT("1.0.0"));
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
		    Run->Test.TestFalse(TEXT("Target free again: no download"), Call.SawState(EArtifactDownloaderState::Downloading));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.0.0"), FileSize);
		    Run->Test.TestFalse(TEXT("Target free again: no part file remains"), Run->HasAnyPart());
	    }
	);
	Run->CheckTargetHash(TEXT("Target free again"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactCrashBeforeSwapKeepsOldFileTest,
    "ArtifactDownloader.CrashBeforeSwapKeepsOldFile",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactCrashBeforeSwapKeepsOldFileTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("CrashBeforeSwap"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->Get(TEXT("The older version"), Run->MakeGet(ItemA, TEXT("1.1.0")), EArtifactOutcome::Ok);

	// As a crash just before the swap leaves it: the old target, no record, a full part.
	Run->WritePart(ItemA, TEXT("1.0.0"), FileSize);
	const TSharedRef<FDiskState> Before = MakeShared<FDiskState>();
	Run->Then(
	    TEXT("Delete the record"),
	    [Run, Before]()
	    {
		    IFileManager::Get().Delete(*FArtifactLocalStore::RecordPath(Run->Folder.Target), false, true, true);
		    *Before = Run->ReadDisk();
		    Run->Test.TestTrue(TEXT("Before: the old target and no record"), Before->bTarget && !Before->bRecord);
	    }
	);
	Run->StopMock();
	Run->Get(
	    TEXT("After the crash, no service"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Offline,
	    [Run, Before](const FGetCall& Call)
	    {
		    Run->Test.TestTrue(TEXT("After the crash: the old file is untouched"), Run->ReadDisk() == *Before);
		    Run->Test.TestEqual(TEXT("After the crash: the part is untouched"), Run->PartSize(ItemA, TEXT("1.0.0")), FileSize);
		    Run->Test.TestFalse(TEXT("After the crash: GetLocalVersion knows nothing"), Run->LocalVersion(ItemA).IsSet());
	    }
	);
	Run->Finish();
	return true;
}

// No secrets, https only

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactHttpLinkEndsGetServiceErrorTest,
    "ArtifactDownloader.HttpLinkEndsGetServiceError",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactHttpLinkEndsGetServiceErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("HttpLink"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);

	// download-info hands out a plain http link to another host.
	Run->SetConfig(MockConfig(TEXT("{'call':'download-info','linkUrl':'http://cdn.example.com/mh.bin?cf_token=adm-link'}")));
	Run->Get(
	    TEXT("Link over http"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::ServiceError,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200"));
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
		    Run->Test.TestFalse(TEXT("Link over http: nothing fetched"), Call.SawState(EArtifactDownloaderState::Downloading));
		    Run->Test.TestFalse(TEXT("Link over http: no target"), FPaths::FileExists(Run->Folder.Target));
		    Run->Test.TestFalse(TEXT("Link over http: no record"), FPaths::FileExists(FArtifactLocalStore::RecordPath(Run->Folder.Target)));
		    CheckFillerKept(*Run, Call.Name);

		    // The origin only. The run checks every Detail for the link's query.
		    Run->Test.TestTrue(
		        TEXT("Link over http: Detail names the link's origin"), Call.Outcome->Detail.Contains(TEXT("link is not https: http://cdn.example.com"))
		    );
		    Run->Test.TestFalse(TEXT("Link over http: Detail does not hold the link's path"), Call.Outcome->Detail.Contains(TEXT("mh.bin")));
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLogHoldsNoSecretsTest, "ArtifactDownloader.LogHoldsNoSecrets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLogHoldsNoSecretsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::JobTestPrivate;

	// The Corrupt row logs each wrong hash as an Error. 0: at least once.
	AddExpectedErrorPlain(TEXT("verify failed"), EAutomationExpectedErrorFlags::Contains, 0);

	// The token and every signed link carry a marker.
	// The run checks each Message and Detail, and Finish searches the log.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("NoSecrets"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	// One Get to each outcome the mock can cause. Each has a target of its own.
	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* ItemId;
		const TCHAR* Faults;
		EArtifactOutcome Expected;
	};
	const FString DropOnce = FString::Printf(TEXT("{'call':'storage','dropAt':%lld,'times':1}"), DropAt);
	const FString DropAlways = FString::Printf(TEXT("{'call':'storage','dropAt':%lld}"), DropAt);
	const FCase Cases[] = {
		{ TEXT("Ok"),		                    ItemA,        TEXT(""),		                                                                             EArtifactOutcome::Ok              },
		{ TEXT("Resume"),                        ItemA,        *DropOnce,		                                                                            EArtifactOutcome::Ok              },
		{ TEXT("NotSignedIn"),                   ItemA,        TEXT("{'call':'download-info','status':401,'detail':'Token expired.'}"),                      EArtifactOutcome::NotSignedIn     },
		{ TEXT("Refused"),                       ItemA,        TEXT("{'call':'download-info','status':403,'detail':'Not for you.'}"),                        EArtifactOutcome::Refused         },
		{ TEXT("LicenseRequired"),               ItemLicensed, TEXT(""),		                                                                             EArtifactOutcome::LicenseRequired },
		{ TEXT("NotFound"),                      ItemA,        TEXT("{'call':'download-info','status':404,'detail':'Not found.'}"),                          EArtifactOutcome::NotFound        },
		{ TEXT("NetworkFailed"),                 ItemA,        *DropAlways,		                                                                          EArtifactOutcome::NetworkFailed   },
		{ TEXT("ServiceError from the service"), ItemA,        TEXT("{'call':'download-info','status':500,'detail':'Broken.'}"),                             EArtifactOutcome::ServiceError    },
		{ TEXT("ServiceError from storage"),     ItemA,        TEXT("{'call':'storage','status':403}"),                                                      EArtifactOutcome::ServiceError    },
		{ TEXT("ServiceError for an http link"),
         ItemA,		                                        TEXT("{'call':'download-info','linkUrl':'http://cdn.example.com/mh.bin?cf_token=adm-link'}"),
         EArtifactOutcome::ServiceError		                                                                                                                                                },
		{ TEXT("Corrupt"),                       ItemA,        TEXT("{'call':'storage','corrupt':true}"),                                                    EArtifactOutcome::Corrupt         },
	};
	for (const FCase& Case : Cases)
	{
		const FString Target = Run->Folder.Folder / Case.Name / TEXT("Model.bin");
		Run->SetConfig(MockConfig(Case.Faults));
		Run->Get(Case.Name, Run->MakeGet(Case.ItemId, TEXT("1.0.0"), Target), Case.Expected, nullptr, 60.0);
	}

	// A folder where the target goes.
	const FString Blocked = Run->Folder.Folder / TEXT("Blocked") / TEXT("Model.bin");
	Run->Then(
	    TEXT("Make the folder"),
	    [Run, Blocked]()
	    {
		    IFileManager::Get().MakeDirectory(*Blocked, true);
	    }
	);
	Run->Get(TEXT("TargetNotWritable"), Run->MakeGet(ItemA, TEXT("1.0.0"), Blocked), EArtifactOutcome::TargetNotWritable);

	// The target held open, where the platform lets a test do that.
	const TSharedRef<TUniquePtr<IFileHandle>> Held = MakeShared<TUniquePtr<IFileHandle>>();
	const bool bCanHold = CanHoldFilesOpen(*this);
	if (bCanHold)
	{
		const FString InUse = Run->Folder.Folder / TEXT("Ok") / TEXT("Model.bin");
		Run->SetConfig(MockConfig());
		Run->Then(
		    TEXT("Hold the target open"),
		    [InUse, Held]()
		    {
			    *Held = HoldOpen(InUse);
		    }
		);
		Run->Get(TEXT("TargetInUse"), Run->MakeGet(ItemA, TEXT("1.1.0"), InUse), EArtifactOutcome::TargetInUse);
		Run->Then(
		    TEXT("Let go of the target"),
		    [Held]()
		    {
			    Held->Reset();
		    }
		);
	}

	// Last: the service cannot be reached.
	Run->StopMock();
	Run->Get(TEXT("Offline"), Run->MakeGet(ItemA, TEXT("1.0.0"), Run->Folder.Folder / TEXT("Offline") / TEXT("Model.bin")), EArtifactOutcome::Offline);

	Run->Then(
	    TEXT("Every outcome was seen"),
	    [Run, bCanHold]()
	    {
		    // DiskFull needs a full disk and InternalError is a bug: no test aims for them.
		    const EArtifactOutcome Wanted[] = {
			    EArtifactOutcome::Ok,
			    EArtifactOutcome::NotSignedIn,
			    EArtifactOutcome::Refused,
			    EArtifactOutcome::LicenseRequired,
			    EArtifactOutcome::NotFound,
			    EArtifactOutcome::Offline,
			    EArtifactOutcome::NetworkFailed,
			    EArtifactOutcome::ServiceError,
			    EArtifactOutcome::TargetNotWritable,
			    EArtifactOutcome::Corrupt,
		    };
		    for (const EArtifactOutcome Outcome : Wanted)
		    {
			    Run->Test.TestTrue(*FString::Printf(TEXT("A Get ended %s"), *UEnum::GetValueAsString(Outcome)), Run->OutcomesSeen.Contains(Outcome));
		    }
		    if (bCanHold)
		    {
			    Run->Test.TestTrue(TEXT("A Get ended TargetInUse"), Run->OutcomesSeen.Contains(EArtifactOutcome::TargetInUse));
		    }
	    }
	);
	Run->Finish();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
