// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "ArtifactDownloaderEngine.h"
#include "ArtifactDownloaderTestFixture.h"
#include "ArtifactMockServer.h"
#include "ArtifactService.h"

// Download engine tests against the Python mock, as timed latent steps.

namespace UE::ArtifactDownloader::EngineTestPrivate
{
using namespace UE::ArtifactDownloader::Tests;

/** Bytes in the mock's file. Not a multiple of its 64 KiB chunk. */
constexpr int64 FileSize = 300000;

/** Bytes in the part before a resume. */
constexpr int64 ResumePoint = 100000;

/** Where the Dropped test cuts the stream. */
constexpr int64 DropAt = 150000;

/** As ResumeFrom of a step: the part's size when the step runs. */
constexpr int64 FromPartSize = -1;

const TCHAR* const ItemId = TEXT("mh-models");

/** One item with one file, and the fault rules given. */
FString Config(const FString& Faults)
{
	return Json(FString::Printf(TEXT("{'items':{'%s':{'files':[{'version':'1.0.0','size':%lld,'seed':7}]}},'faults':[%s]}"), ItemId, FileSize, *Faults));
}

/** A run with a link, an engine and a part file. Its destructor stops the engine first. */
class FEngineTestRun : public FTestRun
{
public:
	explicit FEngineTestRun(FAutomationTestBase& InTest)
	    : FTestRun(InTest)
	    , Folder(TEXT("Engine"))
	    , PartPath(Folder.Target + TEXT(".0a1b2c3d.part"))
	{
	}

	virtual ~FEngineTestRun() override
	{
		Engine.Cancel();
		VerifyHandle.CancelAndWait();
	}

	/** Starts the mock with the fault rules. Service calls carry the token. */
	bool Start(const FString& Faults)
	{
		return StartMock(Config(Faults), FixedToken(SecretToken));
	}

	/** New fault rules for the mock. Links already handed out stay good. */
	void SetFaults(const FString& Faults)
	{
		Then(
		    TEXT("Set faults"),
		    [this, Faults]()
		    {
			    if (!Mock.SetConfigJson(Config(Faults)))
			    {
				    Fail(TEXT("The mock server refused the config."));
			    }
			    Mock.ClearRequests();
		    }
		);
	}

	/** Asks the service for a link to the file. */
	void FetchLink()
	{
		Step(
		    TEXT("Fetch a link"),
		    [this]()
		    {
			    Link.Reset();
			    bLinkReplied = false;
			    const TWeakPtr<FEngineTestRun> WeakRun = SharedThis(this);
			    Service->GetDownloadInfo(
			        ItemId,
			        TEXT("1.0.0"),
			        TEXT("MetaHumanSDK"),
			        false,
			        FOnArtifactLink::CreateLambda(
			            [WeakRun](const FArtifactLinkResult& Result)
			            {
				            if (const TSharedPtr<FEngineTestRun> Pinned = WeakRun.Pin())
				            {
					            if (const FArtifactLink* LinkValue = Result.TryGetValue())
					            {
						            Pinned->Link.Emplace(*LinkValue);
						            Pinned->SeenLinks.Add(LinkValue->Url);
					            }
					            Pinned->bLinkReplied = true;
				            }
			            }
			        )
			    );
		    },
		    [this]()
		    {
			    return bLinkReplied;
		    },
		    [this]()
		    {
			    if (!Link.IsSet() || Link->Size != FileSize)
			    {
				    Fail(TEXT("The mock gave no usable link."));
			    }
		    },
		    StepTimeoutSeconds
		);
	}

	/** Starts one attempt on the link. False with a failed run when Start refuses. */
	bool StartAttempt(const FString& Name, const int64 ResumeFrom)
	{
		if (!Link.IsSet())
		{
			Fail(Name + TEXT(": no link."));
			return false;
		}

		Error.Reset();
		ResultsFired = 0;
		Progress.Reset();

		FArtifactDownloaderSpec Spec;
		Spec.Url = Link->Url;
		Spec.PartPath = PartPath;
		Spec.ExpectedSize = Link->Size;
		Spec.ResumeFrom = ResumeFrom == FromPartSize ? FMath::Max<int64>(IFileManager::Get().FileSize(*PartPath), 0) : ResumeFrom;

		const TWeakPtr<FEngineTestRun> WeakRun = SharedThis(this);
		const FArtifactResult Started = Engine.Start(
		    Spec,
		    FOnArtifactEngineProgress::CreateLambda(
		        [WeakRun](const int64 BytesDone)
		        {
			        if (const TSharedPtr<FEngineTestRun> Pinned = WeakRun.Pin())
			        {
				        Pinned->Progress.Add(BytesDone);
			        }
		        }
		    ),
		    FOnArtifactEngineResult::CreateLambda(
		        [WeakRun](const FArtifactResult& Result)
		        {
			        if (const TSharedPtr<FEngineTestRun> Pinned = WeakRun.Pin())
			        {
				        if (const FArtifactError* ResultError = Result.TryGetError())
				        {
					        Pinned->Error.Emplace(*ResultError);
				        }
				        ++Pinned->ResultsFired;
			        }
		        }
		    )
		);
		if (const FArtifactError* StartError = Started.TryGetError())
		{
			Fail(FString::Printf(TEXT("%s: Start failed: %s."), *Name, *StartError->Detail));
			return false;
		}
		Test.TestTrue(*(Name + TEXT(": running after Start")), Engine.IsRunning());
		return true;
	}

	/** One attempt from ResumeFrom, then Check on its result. */
	void Attempt(const FString& Name, const int64 ResumeFrom, TFunction<void()> Check, const double TimeoutSeconds = StepTimeoutSeconds)
	{
		Step(
		    Name,
		    [this, Name, ResumeFrom]()
		    {
			    StartAttempt(Name, ResumeFrom);
		    },
		    [this]()
		    {
			    return ResultsFired > 0;
		    },
		    [this, Name, Check = MoveTemp(Check)]()
		    {
			    Test.TestEqual(*(Name + TEXT(": one result")), ResultsFired, 1);
			    Test.TestFalse(*(Name + TEXT(": not running after the result")), Engine.IsRunning());
			    Check();
		    },
		    TimeoutSeconds
		);
	}

	/** One attempt that must end with Outcome, and HttpStatus for an error. */
	void AttemptExpecting(const FString& Name, const int64 ResumeFrom, const EArtifactOutcome Outcome, const int32 HttpStatus = 0)
	{
		Attempt(
		    Name,
		    ResumeFrom,
		    [this, Name, Outcome, HttpStatus]()
		    {
			    CheckError(Test, Name, Error, Outcome, HttpStatus);
		    }
		);
	}

	/** A clean download from 0. Its bytes become Reference. */
	void DownloadReference()
	{
		FetchLink();
		AttemptExpecting(TEXT("Reference download"), 0, EArtifactOutcome::Ok);
		KeepReference();
	}

	/** The part as the file's true bytes. */
	void KeepReference()
	{
		Then(
		    TEXT("Keep the reference bytes"),
		    [this]()
		    {
			    if (!FFileHelper::LoadFileToArray(Reference, *PartPath) || Reference.Num() != FileSize)
			    {
				    Fail(TEXT("The download is not on disk at full size."));
			    }
		    }
		);
	}

	/** Makes the part the first Bytes of the file. 0 deletes it. */
	void WritePart(const int64 Bytes)
	{
		Then(
		    TEXT("Write the part"),
		    [this, Bytes]()
		    {
			    IFileManager::Get().Delete(*PartPath, false, true, true);
			    if (Bytes > 0 && !FFileHelper::SaveArrayToFile(TArrayView64<const uint8>(Reference.GetData(), Bytes), *PartPath))
			    {
				    Fail(TEXT("Could not write the part."));
			    }
		    }
		);
	}

	/** True when the part is exactly the first Bytes of the file. */
	bool PartIsPrefix(const int64 Bytes) const
	{
		TArray<uint8> OnDisk;
		if (Bytes == 0)
		{
			return IFileManager::Get().FileSize(*PartPath) <= 0;
		}
		return FFileHelper::LoadFileToArray(OnDisk, *PartPath) && OnDisk.Num() == Bytes && Bytes <= Reference.Num()
		    && FMemory::Memcmp(OnDisk.GetData(), Reference.GetData(), Bytes) == 0;
	}

	void CheckPartIsPrefix(const FString& Name, const int64 Bytes)
	{
		Then(
		    Name,
		    [this, Name, Bytes]()
		    {
			    Test.TestTrue(*FString::Printf(TEXT("%s: the part is the first %lld bytes of the file"), *Name, Bytes), PartIsPrefix(Bytes));
		    }
		);
	}

	/** Verifies the part against the link. */
	void Verify(const FString& Name, const EArtifactOutcome Expected)
	{
		Step(
		    Name,
		    [this, Name]()
		    {
			    if (!Link.IsSet())
			    {
				    Fail(Name + TEXT(": no link."));
				    return;
			    }
			    StartVerify();
			    Test.TestTrue(*(Name + TEXT(": running after VerifyAsync")), VerifyHandle.IsRunning());
		    },
		    [this]()
		    {
			    return VerifiesFired > 0;
		    },
		    [this, Name, Expected]()
		    {
			    Test.TestEqual(*(Name + TEXT(": one result")), VerifiesFired, 1);
			    Test.TestFalse(*(Name + TEXT(": not running after the result")), VerifyHandle.IsRunning());
			    CheckError(Test, Name, VerifyError, Expected);
		    },
		    StepTimeoutSeconds
		);
	}

	void StartVerify()
	{
		VerifyError.Reset();
		VerifiesFired = 0;
		const TWeakPtr<FEngineTestRun> WeakRun = SharedThis(this);
		VerifyHandle = FArtifactDownloaderEngine::VerifyAsync(
		    PartPath,
		    Link->Size,
		    Link->Sha256,
		    FOnArtifactEngineResult::CreateLambda(
		        [WeakRun](const FArtifactResult& Result)
		        {
			        if (const TSharedPtr<FEngineTestRun> Pinned = WeakRun.Pin())
			        {
				        if (const FArtifactError* ResultError = Result.TryGetError())
				        {
					        Pinned->VerifyError.Emplace(*ResultError);
				        }
				        ++Pinned->VerifiesFired;
			        }
		        }
		    )
		);
	}

	/** One storage request since the faults were set, with this status. */
	void CheckOneStorageRequest(const FString& Name, const int32 Status)
	{
		const TArray<FArtifactMockRequest> Found = Requests(TEXT("storage"));
		if (Test.TestEqual(*(Name + TEXT(": one storage request")), Found.Num(), 1))
		{
			Test.TestEqual(*(Name + TEXT(": storage status")), Found[0].Status, Status);
		}
	}

	/** Deleted with the run. */
	FTestFolder Folder;
	FString PartPath;

	FArtifactDownloaderEngine Engine;
	FArtifactVerifyHandle VerifyHandle;

	TOptional<FArtifactLink> Link;
	bool bLinkReplied = false;

	/** The file's true bytes, from a clean download. */
	TArray<uint8> Reference;

	/** Of the last attempt. Unset when it ended whole. */
	TOptional<FArtifactError> Error;
	int32 ResultsFired = 0;
	TArray<int64> Progress;

	/** Of the last verify. Unset on a match. */
	TOptional<FArtifactError> VerifyError;
	int32 VerifiesFired = 0;
};
} // namespace UE::ArtifactDownloader::EngineTestPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactNoTokenSentToStorageTest, "ArtifactDownloader.NoTokenSentToStorage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactNoTokenSentToStorageTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::EngineTestPrivate;

	const TSharedRef<FEngineTestRun> Run = MakeShared<FEngineTestRun>(*this);
	if (!Run->Start(TEXT("")))
	{
		return false;
	}

	// The link call carries the token. Storage answers 400 to a request with one.
	Run->FetchLink();
	Run->Then(
	    TEXT("Forget the link fetch"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
	    }
	);
	Run->Attempt(
	    TEXT("From byte 0"),
	    0,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("From byte 0"), Run->Error, EArtifactOutcome::Ok);
		    Run->CheckOneStorageRequest(TEXT("From byte 0"), 200);

		    bool bRising = !Run->Progress.IsEmpty();
		    for (int32 Index = 1; Index < Run->Progress.Num(); ++Index)
		    {
			    bRising = bRising && Run->Progress[Index] > Run->Progress[Index - 1];
		    }
		    Run->Test.TestTrue(TEXT("From byte 0: progress fired and only rises"), bRising);
		    Run->Test.TestEqual(TEXT("From byte 0: last progress is the whole file"), Run->Progress.IsEmpty() ? 0 : Run->Progress.Last(), FileSize);
	    }
	);
	Run->KeepReference();
	Run->Verify(TEXT("Verify the download"), EArtifactOutcome::Ok);

	// A resume carries no token either.
	Run->SetFaults(TEXT(""));
	Run->WritePart(ResumePoint);
	Run->Attempt(
	    TEXT("Resume"),
	    ResumePoint,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Resume"), Run->Error, EArtifactOutcome::Ok);
		    Run->CheckOneStorageRequest(TEXT("Resume"), 206);
		    Run->Test.TestTrue(TEXT("Resume: the part is the whole file"), Run->PartIsPrefix(FileSize));
		    Run->Test.TestTrue(TEXT("Resume: progress starts after the resume point"), !Run->Progress.IsEmpty() && Run->Progress[0] > ResumePoint);
	    }
	);
	Run->Verify(TEXT("Verify the resumed file"), EArtifactOutcome::Ok);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactEngineDroppedTest, "ArtifactDownloader.Engine.Dropped", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactEngineDroppedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::EngineTestPrivate;

	const TSharedRef<FEngineTestRun> Run = MakeShared<FEngineTestRun>(*this);
	if (!Run->Start(TEXT("")))
	{
		return false;
	}
	Run->DownloadReference();

	// The stream is cut half way once. The bytes that came stay.
	Run->SetFaults(FString::Printf(TEXT("{'call':'storage','dropAt':%lld,'times':1}"), DropAt));
	Run->WritePart(0);
	Run->Attempt(
	    TEXT("Cut at half"),
	    0,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Cut at half"), Run->Error, EArtifactOutcome::NetworkFailed, 200);
		    const int64 PartSize = IFileManager::Get().FileSize(*Run->PartPath);
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("Cut at half: the part has bytes, the cut at most, got %lld"), PartSize), PartSize > 0 && PartSize <= DropAt
		    );
		    Run->Test.TestTrue(TEXT("Cut at half: the part is the start of the file"), Run->PartIsPrefix(PartSize));
	    }
	);
	Run->AttemptExpecting(TEXT("Resume after the cut"), FromPartSize, EArtifactOutcome::Ok);
	Run->CheckPartIsPrefix(TEXT("Resume after the cut"), FileSize);
	Run->Verify(TEXT("Verify after the cut"), EArtifactOutcome::Ok);

	// No reply at all.
	Run->SetFaults(TEXT("{'call':'storage','drop':true}"));
	Run->WritePart(ResumePoint);
	Run->AttemptExpecting(TEXT("Connection closed"), ResumePoint, EArtifactOutcome::NetworkFailed, 0);
	Run->CheckPartIsPrefix(TEXT("Connection closed"), ResumePoint);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactEngineVerifyTest, "ArtifactDownloader.Engine.Verify", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactEngineVerifyTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::EngineTestPrivate;

	const TSharedRef<FEngineTestRun> Run = MakeShared<FEngineTestRun>(*this);
	if (!Run->Start(TEXT("")))
	{
		return false;
	}
	Run->DownloadReference();
	Run->Verify(TEXT("Good file"), EArtifactOutcome::Ok);

	// Right size, wrong bytes: the download is whole and the hash fails.
	Run->SetFaults(TEXT("{'call':'storage','corrupt':true}"));
	Run->WritePart(0);
	Run->Attempt(
	    TEXT("Wrong bytes"),
	    0,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Wrong bytes"), Run->Error, EArtifactOutcome::Ok);
		    Run->Test.TestEqual(TEXT("Wrong bytes: full size on disk"), IFileManager::Get().FileSize(*Run->PartPath), FileSize);
		    Run->Test.TestFalse(TEXT("Wrong bytes: the part is not the file"), Run->PartIsPrefix(FileSize));
	    }
	);
	Run->Verify(TEXT("Full-size part with wrong bytes"), EArtifactOutcome::Corrupt);

	// Cancel: no result, and the file is let go.
	Run->Then(
	    TEXT("Cancel a verify"),
	    [Run]()
	    {
		    Run->StartVerify();
		    Run->VerifyHandle.Cancel();
		    Run->Test.TestFalse(TEXT("Cancel a verify: not running after Cancel"), Run->VerifyHandle.IsRunning());
	    }
	);
	Run->Pause(
	    0.5,
	    [Run]()
	    {
		    Run->Test.TestEqual(TEXT("Cancel a verify: no result"), Run->VerifiesFired, 0);
	    }
	);
	Run->Then(
	    TEXT("Cancel a verify and wait"),
	    [Run]()
	    {
		    // The first verify's worker must let go of the file.
		    Run->VerifyHandle.CancelAndWait();
		    Run->StartVerify();
		    Run->VerifyHandle.CancelAndWait();
		    Run->Test.TestTrue(TEXT("Cancel and wait: the file can be deleted at once"), IFileManager::Get().Delete(*Run->PartPath, true, true, true));
	    }
	);
	Run->Pause(
	    0.5,
	    [Run]()
	    {
		    Run->Test.TestEqual(TEXT("Cancel and wait: no result"), Run->VerifiesFired, 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactEngineCancelTest, "ArtifactDownloader.Engine.Cancel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactEngineCancelTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::EngineTestPrivate;

	const TSharedRef<FEngineTestRun> Run = MakeShared<FEngineTestRun>(*this);
	if (!Run->Start(TEXT("")))
	{
		return false;
	}
	Run->DownloadReference();

	// A slow stream, cancelled once bytes are in.
	Run->SetFaults(TEXT("{'call':'storage','bytesPerSecond':20000}"));
	Run->WritePart(0);

	const TSharedRef<int64> SizeAtCancel = MakeShared<int64>(0);
	Run->Step(
	    TEXT("Cancel mid-stream"),
	    [Run]()
	    {
		    Run->StartAttempt(TEXT("Cancel mid-stream"), 0);
	    },
	    [Run]()
	    {
		    return Run->Engine.GetBytesDone() > 0 || Run->ResultsFired > 0;
	    },
	    [Run, SizeAtCancel]()
	    {
		    Run->Engine.Cancel();
		    *SizeAtCancel = IFileManager::Get().FileSize(*Run->PartPath);
		    Run->Test.TestFalse(TEXT("Cancel mid-stream: not running after Cancel"), Run->Engine.IsRunning());
		    Run->Test.TestEqual(TEXT("Cancel mid-stream: no bytes done when not running"), Run->Engine.GetBytesDone(), static_cast<int64>(0));
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("Cancel mid-stream: the part has some bytes, not all, got %lld"), *SizeAtCancel),
		        *SizeAtCancel > 0 && *SizeAtCancel < FileSize
		    );
	    },
	    StepTimeoutSeconds
	);
	Run->Pause(
	    1.0,
	    [Run, SizeAtCancel]()
	    {
		    Run->Test.TestEqual(TEXT("Cancel mid-stream: no result"), Run->ResultsFired, 0);
		    Run->Test.TestEqual(TEXT("Cancel mid-stream: nothing written after Cancel"), IFileManager::Get().FileSize(*Run->PartPath), *SizeAtCancel);
		    Run->Test.TestTrue(TEXT("Cancel mid-stream: the part is the start of the file"), Run->PartIsPrefix(*SizeAtCancel));
	    }
	);

	// The part is closed, so the next attempt can open it and go on.
	Run->SetFaults(TEXT(""));
	Run->AttemptExpecting(TEXT("Resume after Cancel"), FromPartSize, EArtifactOutcome::Ok);
	Run->CheckPartIsPrefix(TEXT("Resume after Cancel"), FileSize);
	Run->Finish();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
