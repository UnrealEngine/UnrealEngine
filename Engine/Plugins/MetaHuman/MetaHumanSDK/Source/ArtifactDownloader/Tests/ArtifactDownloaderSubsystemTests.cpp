// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "ArtifactDownloaderGetTestRun.h"
#include "ArtifactDownloaderSubsystem.h"
#include "ArtifactDownloaderTestFixture.h"
#include "ArtifactLocalStore.h"

// Subsystem tests against the Python mock: the calls, sign-in, cancel and lifetime.

namespace UE::ArtifactDownloader::SubsystemTestPrivate
{
using namespace UE::ArtifactDownloader::Tests;

/** Bytes of filler in a part that a test writes itself. */
constexpr int64 FillerBytes = 1000;

/** A stream slow enough to act on a Get while it downloads: 300000 bytes take about 3 s. */
const TCHAR* const SlowStream = TEXT("{'call':'storage','bytesPerSecond':100000}");

/** True once the Get is downloading and bytes have moved. */
bool IsMidDownload(const FGetCall& Call)
{
	return Call.IsIn(EArtifactDownloaderState::Downloading) && Call.BytesDone() > 0;
}

/** Cancels the Get and keeps how many callbacks it had by then. */
void CancelNow(FGetTestRun& Run, FGetCall& Call, int32& OutCallbacks)
{
	Run.Test.TestFalse(*(Call.Name + TEXT(": still running at the cancel")), Call.IsDone());
	Call.Handle->Cancel();
	OutCallbacks = Call.Callbacks();
	Run.Test.TestTrue(*(Call.Name + TEXT(": the handle is done once Cancel returns")), Call.Handle->IsDone());

	// Safe to call again.
	Call.Handle->Cancel();
}

/** A caller that can go away while its Get runs. What it saw outlives it. */
class FGoneCaller : public TSharedFromThis<FGoneCaller>
{
public:
	struct FSeen
	{
		int32 Progress = 0;
		int32 Completes = 0;
		bool bMidDownload = false;
	};

	explicit FGoneCaller(const TSharedRef<FSeen>& InSeen)
	    : Seen(InSeen)
	{
	}

	void OnProgress(const FArtifactProgress& Progress)
	{
		++Seen->Progress;
		Seen->bMidDownload = Progress.State == EArtifactDownloaderState::Downloading && Progress.BytesDone > 0;
	}

	void OnComplete(const FArtifactOutcome& Outcome)
	{
		++Seen->Completes;
	}

private:
	TSharedRef<FSeen> Seen;
};
} // namespace UE::ArtifactDownloader::SubsystemTestPrivate

// The calls

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactBadRequestIsRefusedAtOnceTest, "ArtifactDownloader.BadRequestIsRefusedAtOnce", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactBadRequestIsRefusedAtOnceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// Each refusal logs one Error that names the field. 0: at least once.
	const TCHAR* const Fields[] = { TEXT("ItemId"),     TEXT("TargetPath"),         TEXT("Version"),
		                            TEXT("PluginName"), TEXT("AcceptedAgreements"), TEXT("OnComplete") };
	for (const TCHAR* const Field : Fields)
	{
		AddExpectedErrorPlain(FString::Printf(TEXT("refused: %s"), Field), EAutomationExpectedErrorFlags::Contains, 0);
	}

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("BadRequest"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	const TSharedRef<int32> Callbacks = MakeShared<int32>(0);
	Run->Then(
	    TEXT("Refusals"),
	    [Run, Callbacks]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    UArtifactDownloaderSubsystem& Subsystem = *Run->Subsystem;
		    const FString RelativePath = TEXT("Relative/Model.bin");

		    // A good Get, then one field wrong at a time.
		    FArtifactGetRequest GoodGet = Run->MakeGet(ItemA, TEXT("1.0.0"));
		    GoodGet.OnProgress = FOnArtifactProgress::CreateLambda(
		        [Callbacks](const FArtifactProgress&)
		        {
			        ++*Callbacks;
		        }
		    );
		    GoodGet.OnComplete = FOnArtifactGetComplete::CreateLambda(
		        [Callbacks](const FArtifactOutcome&)
		        {
			        ++*Callbacks;
		        }
		    );

		    struct FBadGet
		    {
			    const TCHAR* Name;
			    TFunction<void(FArtifactGetRequest&)> Break;
		    };
		    const FBadGet BadGets[] = {
			    { TEXT("GetItem with an empty ItemId"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.ItemId.Reset();
			      } },
			    { TEXT("GetItem with an empty TargetPath"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.TargetPath.Reset();
			      } },
			    { TEXT("GetItem with a relative TargetPath"),
                 [RelativePath](FArtifactGetRequest& Request)
			      {
			          Request.TargetPath = RelativePath;
			      } },
			    { TEXT("GetItem with a drive-relative TargetPath"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.TargetPath = TEXT("C:foo");
			      } },
			    { TEXT("GetItem with an empty Version"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.Version.Reset();
			      } },
			    { TEXT("GetItem with an empty PluginName"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.PluginName.Reset();
			      } },
			    { TEXT("GetItem with an accepted agreement with no id"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.AcceptedAgreements.AddDefaulted_GetRef().Id = TEXT("eula");
			          Request.AcceptedAgreements.Last().Version = EulaVersion;
			          Request.AcceptedAgreements.AddDefaulted_GetRef().Version = 1;
			      } },
			    { TEXT("GetItem with no OnComplete"),
                 [](FArtifactGetRequest& Request)
			      {
			          Request.OnComplete.Unbind();
			      } },
		    };
		    for (const FBadGet& Bad : BadGets)
		    {
			    FArtifactGetRequest Request = GoodGet;
			    Bad.Break(Request);
			    TSharedPtr<FArtifactRequestHandle> Handle;
			    Test.TestFalse(*FString::Printf(TEXT("%s returns false"), Bad.Name), Subsystem.GetItem(Request, Handle));
			    Test.TestFalse(*FString::Printf(TEXT("%s gives no handle"), Bad.Name), Handle.IsValid());
		    }

		    // The same for a Query.
		    FArtifactQueryRequest GoodQuery;
		    GoodQuery.ItemId = ItemA;
		    GoodQuery.TargetPath = Run->Folder.Target;
		    GoodQuery.OnComplete = FOnArtifactQueryComplete::CreateLambda(
		        [Callbacks](const FArtifactQueryResult&)
		        {
			        ++*Callbacks;
		        }
		    );

		    struct FBadQuery
		    {
			    const TCHAR* Name;
			    TFunction<void(FArtifactQueryRequest&)> Break;
		    };
		    const FBadQuery BadQueries[] = {
			    { TEXT("QueryItem with an empty ItemId"),
                 [](FArtifactQueryRequest& Request)
			      {
			          Request.ItemId.Reset();
			      } },
			    { TEXT("QueryItem with an empty TargetPath"),
                 [](FArtifactQueryRequest& Request)
			      {
			          Request.TargetPath.Reset();
			      } },
			    { TEXT("QueryItem with a relative TargetPath"),
                 [RelativePath](FArtifactQueryRequest& Request)
			      {
			          Request.TargetPath = RelativePath;
			      } },
			    { TEXT("QueryItem with no OnComplete"),
                 [](FArtifactQueryRequest& Request)
			      {
			          Request.OnComplete.Unbind();
			      } },
		    };
		    for (const FBadQuery& Bad : BadQueries)
		    {
			    FArtifactQueryRequest Request = GoodQuery;
			    Bad.Break(Request);
			    TSharedPtr<FArtifactRequestHandle> Handle;
			    Test.TestFalse(*FString::Printf(TEXT("%s returns false"), Bad.Name), Subsystem.QueryItem(Request, Handle));
			    Test.TestFalse(*FString::Printf(TEXT("%s gives no handle"), Bad.Name), Handle.IsValid());
		    }

		    // And for GetLocalVersion.
		    FArtifactLocalResult Local;
		    Local.LocalVersion = TEXT("stale");
		    Test.TestFalse(TEXT("GetLocalVersion with an empty ItemId returns false"), Subsystem.GetLocalVersion(FString(), Run->Folder.Target, Local));
		    Test.TestFalse(TEXT("GetLocalVersion with an empty TargetPath returns false"), Subsystem.GetLocalVersion(ItemA, FString(), Local));
		    Test.TestFalse(TEXT("GetLocalVersion with a relative TargetPath returns false"), Subsystem.GetLocalVersion(ItemA, RelativePath, Local));
		    Test.TestFalse(TEXT("A refused GetLocalVersion says nothing is on disk"), Local.LocalVersion.IsSet());

		    // Nothing else is checked up front: a bad version text and no OnProgress are accepted.
		    FArtifactGetRequest OddGet = GoodGet;
		    OddGet.Version = TEXT("not a version");
		    OddGet.OnProgress.Unbind();
		    TSharedPtr<FArtifactRequestHandle> OddHandle;
		    Test.TestTrue(TEXT("GetItem does not check the version text"), Subsystem.GetItem(OddGet, OddHandle));
		    if (Test.TestTrue(TEXT("An accepted Get gives a handle"), OddHandle.IsValid()))
		    {
			    // Before it starts: the service would refuse the text with a 400.
			    OddHandle->Cancel();
		    }
	    }
	);
	Run->Pause(
	    1.0,
	    [Run, Callbacks]()
	    {
		    Run->Test.TestEqual(TEXT("Refusals: no callback"), *Callbacks, 0);
		    Run->Test.TestEqual(TEXT("Refusals: nothing on disk"), Run->CountFiles(), 0);
		    Run->ExpectRequests(TEXT("Refusals"), nullptr, TEXT(""));
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalVersionReadsTheRecordTest,
    "ArtifactDownloader.LocalVersionReadsTheRecord",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalVersionReadsTheRecordTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("LocalVersion"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}

	Run->Then(
	    TEXT("Before any Get"),
	    [Run]()
	    {
		    Run->Test.TestFalse(TEXT("Before any Get: nothing on disk"), Run->LocalVersion(ItemA).IsSet());
	    }
	);
	Run->Get(TEXT("A good Get"), Run->MakeGet(ItemA, TEXT("1.0.0")), EArtifactOutcome::Ok);
	Run->ClearRequests();
	Run->Then(
	    TEXT("Read, break and read again"),
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    const FString& Target = Run->Folder.Target;
		    const FString RecordFile = FArtifactLocalStore::RecordPath(Target);

		    FArtifactLocalResult Local;
		    Test.TestTrue(TEXT("After a good Get: GetLocalVersion returns true"), Run->Subsystem->GetLocalVersion(ItemA, Target, Local));
		    Test.TestEqual(TEXT("After a good Get: the version"), Local.LocalVersion.Get(FString()), FString(TEXT("1.0.0")));
		    Test.TestEqual(TEXT("After a good Get: the size"), Local.LocalSize, FileSize);
		    Test.TestFalse(TEXT("After a good Get: nothing known for another item"), Run->LocalVersion(ItemB).IsSet());

		    // A record we cannot read.
		    FString GoodRecord;
		    if (!FFileHelper::LoadFileToString(GoodRecord, *RecordFile) || !FFileHelper::SaveStringToFile(TEXT("{ junk"), *RecordFile))
		    {
			    Run->Fail(TEXT("Could not rewrite the record."));
			    return;
		    }
		    Test.TestTrue(TEXT("Junk in the record: GetLocalVersion still returns true"), Run->Subsystem->GetLocalVersion(ItemA, Target, Local));
		    Test.TestFalse(TEXT("Junk in the record: nothing on disk"), Local.LocalVersion.IsSet());
		    Test.TestEqual(TEXT("Junk in the record: no size"), Local.LocalSize, static_cast<int64>(0));

		    // A good record whose target is gone.
		    if (!FFileHelper::SaveStringToFile(GoodRecord, *RecordFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		    {
			    Run->Fail(TEXT("Could not put the record back."));
			    return;
		    }
		    Test.TestEqual(TEXT("The record put back: the version again"), Run->LocalVersion(ItemA).Get(FString()), FString(TEXT("1.0.0")));
		    IFileManager::Get().Delete(*Target, false, true, true);
		    Test.TestFalse(TEXT("The target deleted: nothing on disk"), Run->LocalVersion(ItemA).IsSet());

		    // No network in any of it.
		    Run->ExpectRequests(TEXT("GetLocalVersion"), nullptr, TEXT(""));
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactQueryShowsLiveAndLocalTest, "ArtifactDownloader.QueryShowsLiveAndLocal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactQueryShowsLiveAndLocalTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Query"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	const FString& Target = Run->Folder.Target;

	// One version on disk. The acceptance that got it there is then taken off the service.
	FArtifactGetRequest First = Run->MakeGet(ItemLicensed, TEXT("1.0.0"));
	First.AcceptedAgreements.AddDefaulted_GetRef().Id = TEXT("eula");
	First.AcceptedAgreements.Last().Version = EulaVersion;
	Run->Get(TEXT("One version on disk"), First, EArtifactOutcome::Ok);
	Run->SetConfig(MockConfig());

	Run->Query(
	    TEXT("Three versions, one live, one agreement"),
	    ItemLicensed,
	    Target,
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestEqual(TEXT("Query: LiveVersion"), Result.LiveVersion.Get(FString()), FString(TEXT("1.2.1")));
		    Test.TestEqual(TEXT("Query: LiveSize"), Result.LiveSize, LiveSize);
		    Test.TestEqual(TEXT("Query: LocalVersion"), Result.LocalVersion.Get(FString()), FString(TEXT("1.0.0")));

		    // In the order the service lists them, not sorted.
		    if (Test.TestEqual(TEXT("Query: three versions"), Result.Versions.Num(), 3))
		    {
			    Test.TestEqual(TEXT("Query: first version"), Result.Versions[0].Version, FString(TEXT("1.0.0")));
			    Test.TestEqual(TEXT("Query: first size"), Result.Versions[0].Size, FileSize);
			    Test.TestEqual(TEXT("Query: second version"), Result.Versions[1].Version, FString(TEXT("1.2.1")));
			    Test.TestEqual(TEXT("Query: second size"), Result.Versions[1].Size, LiveSize);
			    Test.TestEqual(TEXT("Query: third version"), Result.Versions[2].Version, FString(TEXT("1.1.0")));
			    Test.TestEqual(TEXT("Query: third size"), Result.Versions[2].Size, SmallSize);
		    }
		    if (Test.TestEqual(TEXT("Query: one agreement to accept"), Result.Agreements.Num(), 1))
		    {
			    Test.TestEqual(TEXT("Query: the agreement's id"), Result.Agreements[0].Id, FString(TEXT("eula")));
			    Test.TestEqual(TEXT("Query: the agreement's current version"), Result.Agreements[0].Version, EulaVersion);
			    Test.TestEqual(TEXT("Query: the agreement's text"), Result.Agreements[0].Text, FString(EulaText));
		    }

		    // A Query accepts nothing and downloads nothing.
		    Run->ExpectRequests(TEXT("Query"), TEXT("agreement-accept"), TEXT(""));
		    Run->ExpectRequests(TEXT("Query"), TEXT("download-info"), TEXT(""));
		    Run->ExpectRequests(TEXT("Query"), TEXT("storage"), TEXT(""));
	    }
	);

	// Nothing is labelled live, nothing on disk, no agreement.
	Run->Query(
	    TEXT("No live version"),
	    ItemNotLive,
	    Run->Folder.Folder / TEXT("Draft.bin"),
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestFalse(TEXT("No live version: LiveVersion is unset"), Result.LiveVersion.IsSet());
		    Test.TestEqual(TEXT("No live version: LiveSize is 0"), Result.LiveSize, static_cast<int64>(0));
		    Test.TestEqual(TEXT("No live version: the one version is listed"), Result.Versions.Num(), 1);
		    Test.TestFalse(TEXT("No live version: LocalVersion is unset"), Result.LocalVersion.IsSet());
		    Test.TestEqual(TEXT("No live version: no agreements"), Result.Agreements.Num(), 0);
	    }
	);

	// Two agreements, one accepted on the service: only the other is listed.
	Run->SetConfig(MockConfig(FString(), FString::Printf(TEXT("'eula':%d"), EulaVersion)));
	Run->Query(
	    TEXT("Two agreements, one accepted"),
	    ItemTwoAgreements,
	    Run->Folder.Folder / TEXT("Two.bin"),
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (Test.TestEqual(TEXT("Two agreements: one still to accept"), Result.Agreements.Num(), 1))
		    {
			    Test.TestEqual(TEXT("Two agreements: the one not accepted"), Result.Agreements[0].Id, FString(TEXT("terms")));
			    Test.TestEqual(TEXT("Two agreements: its current version"), Result.Agreements[0].Version, TermsVersion);
			    Test.TestEqual(TEXT("Two agreements: its text"), Result.Agreements[0].Text, FString(TermsText));
		    }
		    Run->ExpectRequests(TEXT("Two agreements"), TEXT("agreement-accept"), TEXT(""));
	    }
	);

	// An item the service does not have.
	Run->Query(
	    TEXT("Unknown item"),
	    TEXT("no-such-item"),
	    Target,
	    EArtifactOutcome::NotFound,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestTrue(TEXT("Unknown item: nothing from the service"), Result.Versions.IsEmpty() && !Result.LiveVersion.IsSet());
	    }
	);

	// A Query does not wait behind a running Get.
	Run->SetConfig(MockConfig(SlowStream));
	const TSharedRef<FGetCall> Slow = Run->StartGet(TEXT("A slow Get"), Run->MakeGet(ItemA, TEXT("1.0.0"), Run->Folder.Folder / TEXT("Slow.bin")));
	Run->When(
	    TEXT("Wait for the download"),
	    [Slow]()
	    {
		    return Slow->IsDone() || IsMidDownload(*Slow);
	    }
	);
	Run->Query(
	    TEXT("Query next to a Get"),
	    ItemLicensed,
	    Target,
	    EArtifactOutcome::Ok,
	    [Run, Slow](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestFalse(TEXT("Query next to a Get: the Get still runs"), Slow->IsDone());
	    },
	    2.0
	);
	Run->Await(Slow, EArtifactOutcome::Ok);

	// With no service: Offline, and still what is on disk.
	Run->StopMock();
	Run->Query(
	    TEXT("Query with no service"),
	    ItemLicensed,
	    Target,
	    EArtifactOutcome::Offline,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestEqual(TEXT("No service: LocalVersion"), Result.LocalVersion.Get(FString()), FString(TEXT("1.0.0")));
		    Test.TestFalse(TEXT("No service: LiveVersion is unset"), Result.LiveVersion.IsSet());
		    Test.TestTrue(TEXT("No service: no versions"), Result.Versions.IsEmpty());
		    Test.TestTrue(TEXT("No service: no agreements"), Result.Agreements.IsEmpty());
	    }
	);
	Run->Finish();
	return true;
}

// Sign-in

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactHostSignedOutStartsSignInTest, "ArtifactDownloader.HostSignedOutStartsSignIn", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactHostSignedOutStartsSignInTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// The client has a token, but the host says signed out. The host's word comes first.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("HostSignedOut"));
	if (!Run->Start(MockConfig(), EGetTestHost::SignedOut))
	{
		return false;
	}
	Run->Account.bCanSignIn = true;

	// Each ends NotSignedIn with nothing sent. Calls: StartSignIn calls by then.
	const auto ExpectGet = [Run](const TCHAR* Name, const int32 Calls)
	{
		Run->Get(
		    Name,
		    Run->MakeGet(ItemA, TEXT("1.0.0")),
		    EArtifactOutcome::NotSignedIn,
		    [Run, Calls](const FGetCall& Call)
		    {
			    Run->Test.TestEqual(*(Call.Name + TEXT(": StartSignIn calls so far")), Run->Account.StartSignInCalls, Calls);
			    Run->Test.TestEqual(*(Call.Name + TEXT(": Message asks to sign in")), Call.Outcome->Message.ToString(), FString(SignInMessage));
			    Run->ExpectRequests(Call.Name, nullptr, TEXT(""));
			    Run->Test.TestEqual(*(Call.Name + TEXT(": nothing written")), Run->CountFiles(), 0);
		    }
		);
	};
	const auto ExpectQuery = [Run](const TCHAR* Name, const int32 Calls)
	{
		const FString QueryName = Name;
		Run->Query(
		    QueryName,
		    ItemA,
		    Run->Folder.Target,
		    EArtifactOutcome::NotSignedIn,
		    [Run, QueryName, Calls](const FArtifactQueryResult& Result)
		    {
			    Run->Test.TestEqual(*(QueryName + TEXT(": StartSignIn calls so far")), Run->Account.StartSignInCalls, Calls);
			    Run->ExpectRequests(QueryName, nullptr, TEXT(""));
			    Run->Test.TestTrue(*(QueryName + TEXT(": nothing from the service")), Result.Versions.IsEmpty() && !Result.LiveVersion.IsSet());
		    }
		);
	};

	// Once. The host is then signing in and cannot be asked again.
	ExpectGet(TEXT("First Get"), 1);
	ExpectGet(TEXT("Second Get"), 1);
	ExpectQuery(TEXT("A Query after the Gets"), 1);

	// The sign-in failed: still signed out, and the host can sign in again. The next ask goes out.
	Run->Then(
	    TEXT("The sign-in fails"),
	    [Run]()
	    {
		    Run->Account.bCanSignIn = true;
		    Run->Account.Changed.Broadcast();
	    }
	);
	ExpectQuery(TEXT("A Query after the change"), 2);
	ExpectGet(TEXT("A Get after the change"), 2);

	// The host cannot sign in now: never called.
	Run->Then(
	    TEXT("The host cannot sign in"),
	    [Run]()
	    {
		    Run->Account.bCanSignIn = false;
		    Run->Account.Changed.Broadcast();
	    }
	);
	ExpectGet(TEXT("A Get when the host cannot sign in"), 2);
	ExpectQuery(TEXT("A Query when the host cannot sign in"), 2);

	// The host signs in: the same Get works.
	Run->Then(
	    TEXT("The host signs in"),
	    [Run]()
	    {
		    Run->Account.SetSignedIn(true);
	    }
	);
	Run->Get(
	    TEXT("A Get once signed in"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->Test.TestEqual(TEXT("Once signed in: StartSignIn is not called again"), Run->Account.StartSignInCalls, 2);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactHostSignOutDuringGetTest, "ArtifactDownloader.HostSignOutDuringGet", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactHostSignOutDuringGetTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("SignOutDuringGet"));
	if (!Run->Start(MockConfig(SlowStream)))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	const TSharedRef<FGetCall> Call = Run->StartGet(TEXT("A slow Get"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	Run->When(
	    TEXT("Sign out mid-download"),
	    [Call]()
	    {
		    return Call->IsDone() || IsMidDownload(*Call);
	    },
	    [Run, Call]()
	    {
		    Run->Test.TestFalse(TEXT("A slow Get: still running at the sign-out"), Call->IsDone());

		    // The host could sign in again at once. ADM must not open the window right after a sign-out.
		    Run->Account.bCanSignIn = true;
		    Run->Account.SetSignedIn(false);
	    }
	);
	Run->Await(
	    Call,
	    EArtifactOutcome::NotSignedIn,
	    [Run](const FGetCall& Done)
	    {
		    const int64 PartSize = Run->PartSize(ItemA, TEXT("1.0.0"));
		    Run->Test.TestTrue(*FString::Printf(TEXT("Signed out: the part is kept, %lld bytes"), PartSize), PartSize > 0 && PartSize < FileSize);
		    Run->Test.TestFalse(TEXT("Signed out: no target"), FPaths::FileExists(Run->Folder.Target));
		    Run->Test.TestEqual(TEXT("Signed out: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
		    Run->Test.TestEqual(TEXT("Signed out: Message asks to sign in"), Done.Outcome->Message.ToString(), FString(SignInMessage));
	    },
	    3.0
	);
	Run->Pause(
	    1.5,
	    [Run, Call]()
	    {
		    Run->Test.TestEqual(TEXT("Signed out: still one OnComplete"), Call->Completes, 1);
		    Run->Test.TestTrue(TEXT("Signed out: no progress after Done"), Call->IsIn(EArtifactDownloaderState::Done));
	    }
	);

	// Signed in again, the next Get resumes from the part.
	Run->Then(
	    TEXT("Sign in again"),
	    [Run]()
	    {
		    Run->Account.SetSignedIn(true);
		    Run->Mock.ClearRequests();
	    }
	);
	Run->Get(
	    TEXT("A Get after signing in"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Done)
	    {
		    Run->ExpectRequests(Done.Name, TEXT("storage"), TEXT("206"));
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("A Get after signing in"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactNoHostIsAnonymousTest, "ArtifactDownloader.NoHostIsAnonymous", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactNoHostIsAnonymousTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// A token is at hand, but with no host account it is not read or sent.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("NoHost"));
	if (!Run->Start(MockConfig(), EGetTestHost::None))
	{
		return false;
	}

	Run->Get(
	    TEXT("Get with no host"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectToken(Call.Name, false);
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT("200"));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.0.0"), FileSize);
		    Run->Test.TestEqual(TEXT("Get with no host: the token is not read"), Run->TokenReads, 0);
	    }
	);
	Run->CheckTargetHash(TEXT("Get with no host"), ItemA, TEXT("1.0.0"));
	Run->ClearRequests();
	Run->Query(
	    TEXT("Query with no host"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    Run->ExpectToken(TEXT("Query with no host"), false);
		    Run->Test.TestEqual(TEXT("Query with no host: the versions"), Result.Versions.Num(), 3);
		    Run->Test.TestEqual(TEXT("Query with no host: the token is not read"), Run->TokenReads, 0);
	    }
	);

	// A 401 is still NotSignedIn. There is no host to ask.
	Run->SetConfig(MockConfig(TEXT("{'call':'item','status':401,'detail':'Sign in.'}")));
	Run->Get(
	    TEXT("A 401 with no host"),
	    Run->MakeGet(ItemB, TEXT("2.0.0"), Run->Folder.Folder / TEXT("Other.bin")),
	    EArtifactOutcome::NotSignedIn,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, nullptr, TEXT("401"));
		    Run->ExpectToken(Call.Name, false);
		    Run->Test.TestEqual(TEXT("A 401 with no host: Message asks to sign in"), Call.Outcome->Message.ToString(), FString(SignInMessage));
		    Run->Test.TestEqual(TEXT("No host: the unused account is never asked to sign in"), Run->Account.StartSignInCalls, 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactHostRegistersDuringAnonymousGetTest,
    "ArtifactDownloader.HostRegistersDuringAnonymousGet",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactHostRegistersDuringAnonymousGetTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("HostRegisters"));
	if (!Run->Start(MockConfig(SlowStream), EGetTestHost::None))
	{
		return false;
	}

	// A host that registers while a Get runs waits for it: the Get goes on with no token.
	const TSharedRef<FGetCall> First = Run->StartGet(TEXT("An anonymous Get"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	Run->When(
	    TEXT("The host is there mid-download"),
	    [First]()
	    {
		    return First->IsDone() || IsMidDownload(*First);
	    },
	    [Run, First]()
	    {
		    Run->Test.TestFalse(TEXT("An anonymous Get: still running"), First->IsDone());
		    Run->ExpectToken(First->Name, false);
		    Run->Mock.ClearRequests();

		    // The host could open its sign-in. ADM must not ask for that here.
		    Run->Account.bSignedIn = true;
		    Run->Account.bCanSignIn = true;
		    Run->HostAccount = &Run->Account;
	    }
	);

	// A Query sent while the Get runs is anonymous too.
	Run->Query(
	    TEXT("A Query while the Get runs"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run, First](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestFalse(TEXT("An anonymous Get: still running after the Query"), First->IsDone());
		    Run->ExpectToken(TEXT("A Query while the Get runs"), false);
		    Run->Test.TestFalse(TEXT("A Query while the Get runs: the host is not watched yet"), Run->Account.Changed.IsBound());
	    }
	);
	Run->Await(
	    First,
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Done)
	    {
		    Run->Test.TestEqual(*(Done.Name + TEXT(": the token is not read")), Run->TokenReads, 0);
		    Run->Test.TestEqual(*(Done.Name + TEXT(": the host is not asked to sign in")), Run->Account.StartSignInCalls, 0);
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("An anonymous Get"), ItemA, TEXT("1.0.0"));

	// Nothing runs now, so the next request finds the host and sends the token.
	Run->ClearRequests();
	Run->Query(
	    TEXT("A Query once the Get is done"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    Run->ExpectToken(TEXT("A Query once the Get is done"), true);
		    Run->Test.TestTrue(TEXT("A Query once the Get is done: the host is watched"), Run->Account.Changed.IsBound());
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactHostUnregistersDuringGetTest,
    "ArtifactDownloader.HostUnregistersDuringGet",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactHostUnregistersDuringGetTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("HostUnregisters"));
	if (!Run->Start(MockConfig(SlowStream)))
	{
		return false;
	}

	// Token reads at the moment the host went.
	const TSharedRef<int32> TokenReads = MakeShared<int32>(0);

	const TSharedRef<FGetCall> First = Run->StartGet(TEXT("A signed-in Get"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	Run->When(
	    TEXT("The host unregisters mid-download"),
	    [First]()
	    {
		    return First->IsDone() || IsMidDownload(*First);
	    },
	    [Run, First, TokenReads]()
	    {
		    Run->Test.TestFalse(TEXT("A signed-in Get: still running"), First->IsDone());
		    Run->ExpectToken(First->Name, true);
		    Run->Mock.ClearRequests();

		    // The host could open its sign-in. ADM must not ask a host that has gone.
		    Run->Account.bCanSignIn = true;
		    Run->HostAccount = nullptr;
		    UE::ArtifactDownloader::FSubsystemTestHook::UnregisterHost(*Run->Subsystem, Run->Account);
		    Run->Test.TestFalse(TEXT("The host unregistered: it is no longer watched"), Run->Account.Changed.IsBound());
		    *TokenReads = Run->TokenReads;
	    }
	);

	// The client of the running Get is the signed-in one. A new request must not use it with no host.
	Run->Query(
	    TEXT("A Query while the Get runs"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::NotSignedIn,
	    [Run, First, TokenReads](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestFalse(TEXT("A signed-in Get: still running after the Query"), First->IsDone());
		    Run->ExpectRequests(TEXT("A Query while the Get runs"), TEXT("item"), TEXT(""));
		    Run->Test.TestEqual(TEXT("A Query while the Get runs: the token is not read"), Run->TokenReads, *TokenReads);
		    Run->Test.TestEqual(TEXT("A Query while the Get runs: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
	    }
	);
	Run->Await(
	    First,
	    EArtifactOutcome::Ok,
	    [Run, TokenReads](const FGetCall& Done)
	    {
		    Run->Test.TestEqual(*(Done.Name + TEXT(": the token is not read after the host went")), Run->TokenReads, *TokenReads);
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("A signed-in Get"), ItemA, TEXT("1.0.0"));

	// Nothing runs now, so the next request is anonymous.
	Run->ClearRequests();
	Run->Query(
	    TEXT("A Query once the Get is done"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run, TokenReads](const FArtifactQueryResult& Result)
	    {
		    Run->ExpectToken(TEXT("A Query once the Get is done"), false);
		    Run->Test.TestEqual(TEXT("A Query once the Get is done: the token is not read"), Run->TokenReads, *TokenReads);
		    Run->Test.TestEqual(TEXT("A Query once the Get is done: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLateHostIsPickedUpTest, "ArtifactDownloader.LateHostIsPickedUp", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLateHostIsPickedUpTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// No host yet, as when the host registers after the subsystem starts.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("LateHost"));
	if (!Run->Start(MockConfig(SlowStream), EGetTestHost::None))
	{
		return false;
	}

	Run->Query(
	    TEXT("Before the host is there"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    Run->ExpectToken(TEXT("Before the host is there"), false);
		    Run->Test.TestFalse(TEXT("Before the host is there: nobody watches the account"), Run->Account.Changed.IsBound());
	    }
	);

	// The host registers, signed in. The next request finds it.
	Run->Then(
	    TEXT("The host registers"),
	    [Run]()
	    {
		    Run->Account.bSignedIn = true;
		    Run->HostAccount = &Run->Account;
	    }
	);
	const TSharedRef<FGetCall> Call = Run->StartGet(TEXT("Once the host is there"), Run->MakeGet(ItemA, TEXT("1.0.0")));

	// It is watched from then on: its sign-out ends the Get.
	Run->When(
	    TEXT("Sign out mid-download"),
	    [Call]()
	    {
		    return Call->IsDone() || IsMidDownload(*Call);
	    },
	    [Run, Call]()
	    {
		    Run->Test.TestFalse(TEXT("Once the host is there: the Get runs"), Call->IsDone());
		    Run->Test.TestTrue(TEXT("Once the host is there: the account is watched"), Run->Account.Changed.IsBound());
		    Run->Account.SetSignedIn(false);
	    }
	);
	Run->Await(Call, EArtifactOutcome::NotSignedIn, nullptr, 3.0);

	// Signed in again, the Get goes through.
	Run->Then(
	    TEXT("Sign in again"),
	    [Run]()
	    {
		    Run->Account.SetSignedIn(true);
	    }
	);
	Run->Get(TEXT("Signed in again"), Run->MakeGet(ItemA, TEXT("1.0.0")), EArtifactOutcome::Ok, nullptr, 30.0);
	Run->CheckTargetHash(TEXT("Signed in again"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArtifactHostSwapTest, "ArtifactDownloader.HostSwap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArtifactHostSwapTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("HostSwap"));
	if (!Run->Start(MockConfig(SlowStream)))
	{
		return false;
	}

	// Host A is found and watched by the first request.
	Run->Query(
	    TEXT("A Query with host A"),
	    ItemA,
	    Run->Folder.Target,
	    EArtifactOutcome::Ok,
	    [Run](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestTrue(TEXT("Host A is watched"), Run->Account.Changed.IsBound());
		    Run->Test.TestFalse(TEXT("Host B is not watched yet"), Run->SecondAccount.Changed.IsBound());
	    }
	);

	// Host B takes over. The next request finds it.
	Run->Then(
	    TEXT("Swap the host"),
	    [Run]()
	    {
		    Run->HostAccount = &Run->SecondAccount;
	    }
	);
	const TSharedRef<FGetCall> Call = Run->StartGet(TEXT("A Get with host B"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	Run->When(
	    TEXT("Host A signs out mid-download"),
	    [Call]()
	    {
		    return Call->IsDone() || IsMidDownload(*Call);
	    },
	    [Run]()
	    {
		    Run->Test.TestFalse(TEXT("After the swap: host A is no longer watched"), Run->Account.Changed.IsBound());
		    Run->Test.TestTrue(TEXT("After the swap: host B is watched"), Run->SecondAccount.Changed.IsBound());
		    Run->Account.SetSignedIn(false);
	    }
	);

	// Host A's sign-out means nothing now. Host B's ends the Get.
	Run->Pause(
	    0.5,
	    [Run, Call]()
	    {
		    Run->Test.TestFalse(TEXT("Host A signed out: the Get still runs"), Call->IsDone());
		    Run->SecondAccount.SetSignedIn(false);
	    }
	);
	Run->Await(Call, EArtifactOutcome::NotSignedIn, nullptr, 3.0);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactUrlChangeWaitsForIdleTest, "ArtifactDownloader.UrlChangeWaitsForIdle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactUrlChangeWaitsForIdleTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// A slow stream that drops once: the Get needs a fresh link after the URL changed.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("UrlChange"));
	if (!Run->Start(MockConfig(TEXT("{'call':'storage','dropAt':150000,'bytesPerSecond':100000,'times':1}"))))
	{
		return false;
	}

	const TSharedRef<FString> MockUrl = MakeShared<FString>();
	const TSharedRef<FGetCall> Running = Run->StartGet(TEXT("A Get on the old URL"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	Run->When(
	    TEXT("Change the URL mid-download"),
	    [Running]()
	    {
		    return Running->IsDone() || IsMidDownload(*Running);
	    },
	    [Run, Running, MockUrl]()
	    {
		    Run->Test.TestFalse(TEXT("A Get on the old URL: still running at the change"), Running->IsDone());

		    // Nothing listens there.
		    *MockUrl = Run->ServiceUrl;
		    Run->ServiceUrl = TEXT("http://127.0.0.1:9");
	    }
	);

	// A Query that starts while the Get runs still uses the old URL.
	Run->Query(
	    TEXT("A Query while the Get runs"),
	    ItemB,
	    Run->Folder.Folder / TEXT("Other.bin"),
	    EArtifactOutcome::Ok,
	    [Run, Running](const FArtifactQueryResult& Result)
	    {
		    Run->Test.TestFalse(TEXT("A Query while the Get runs: the Get still runs"), Running->IsDone());
	    },
	    2.0
	);

	// The Get's fresh link comes from the old URL, and it ends Ok.
	Run->Await(
	    Running,
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->Test.TestEqual(TEXT("A Get on the old URL: two attempts"), Call.MaxAttempt(), 2);
		    Run->ExpectRequests(Call.Name, TEXT("download-info"), TEXT("200 200"));
		    Run->Mock.ClearRequests();
	    },
	    30.0
	);

	// Idle now: the next request reads the new URL, where no service is.
	const FString SecondTarget = Run->Folder.Folder / TEXT("Second.bin");
	Run->Get(
	    TEXT("A Get on the new URL"),
	    Run->MakeGet(ItemA, TEXT("1.1.0"), SecondTarget),
	    EArtifactOutcome::Offline,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, nullptr, TEXT(""));
	    }
	);

	// And back again.
	Run->Then(
	    TEXT("Change the URL back"),
	    [Run, MockUrl]()
	    {
		    Run->ServiceUrl = *MockUrl;
	    }
	);
	Run->Get(TEXT("A Get on the old URL again"), Run->MakeGet(ItemA, TEXT("1.1.0"), SecondTarget), EArtifactOutcome::Ok);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSignOutCancelsAllTest, "ArtifactDownloader.SignOutCancelsAll", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSignOutCancelsAllTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// The real retry count, so the 503 is waited on.
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("SignOutCancelsAll"), QuickLimits(3));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));
	Run->WritePart(ItemA, TEXT("1.0.0"), FillerBytes);

	// The Get's link call waits 6 s on a 503. The Query's item call is slow.
	Run->SetConfig(MockConfig(
	    FString::Printf(TEXT("{'call':'download-info','id':'%s','status':503,'retryAfter':6},{'call':'item','id':'%s','delay':8}"), ItemA, ItemB)
	));
	const TSharedRef<FGetCall> Get = Run->StartGet(TEXT("A Get waiting on Retry-After"), Run->MakeGet(ItemA, TEXT("1.0.0")));

	// A second Get waits behind it. The steps below give it the tick its Queued report needs.
	const TSharedRef<FGetCall> Queued =
	    Run->StartGet(TEXT("A Get queued behind it"), Run->MakeGet(ItemA, TEXT("1.1.0"), Run->Folder.Folder / TEXT("Queued.bin")));
	Run->When(
	    TEXT("Wait for the 503"),
	    [Run, Get]()
	    {
		    return Get->IsDone() || Run->Requests(TEXT("download-info")).Num() > 0;
	    }
	);

	const TSharedRef<FQueryCall> Query = MakeShared<FQueryCall>();
	Query->Name = TEXT("A Query in flight");
	Run->Then(
	    TEXT("Start the Query"),
	    [Run, Query]()
	    {
		    Run->BeginQuery(Query, ItemB, Run->Folder.Folder / TEXT("Other.bin"));
	    }
	);

	// Started in the same step as the sign-out, so it has not run yet.
	const TSharedRef<FQueryCall> LateQuery = MakeShared<FQueryCall>();
	LateQuery->Name = TEXT("A Query not started yet");

	const TSharedRef<double> SignedOutAt = MakeShared<double>(0.0);
	Run->Pause(
	    1.0,
	    [Run, Get, Queued, Query, LateQuery, SignedOutAt]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestFalse(TEXT("Before the sign-out: the Get still runs"), Get->IsDone());
		    Test.TestTrue(TEXT("Before the sign-out: the Get waits in FetchingLink"), Get->IsIn(EArtifactDownloaderState::FetchingLink));
		    Test.TestFalse(TEXT("Before the sign-out: the Query still runs"), Query->IsDone());
		    Run->ExpectRequests(TEXT("Before the sign-out"), TEXT("download-info"), TEXT("503"));
		    Test.TestEqual(TEXT("Before the sign-out: the second Get is Queued"), Queued->StateOrder(), FString(TEXT("Queued")));

		    Run->BeginQuery(LateQuery, ItemA, Run->Folder.Target);
		    Run->Account.bCanSignIn = true;
		    *SignedOutAt = FPlatformTime::Seconds();
		    Run->Account.SetSignedIn(false);
	    }
	);
	Run->Await(
	    Get,
	    EArtifactOutcome::NotSignedIn,
	    [Run, SignedOutAt](const FGetCall& Call)
	    {
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("The Get ends at once, %.2f s after the sign-out"), Call.CompletedAt - *SignedOutAt),
		        Call.CompletedAt - *SignedOutAt < 2.0
		    );
		    Run->Test.TestEqual(TEXT("The Get's part is kept as it was"), Run->PartSize(ItemA, TEXT("1.0.0")), FillerBytes);
	    },
	    3.0
	);
	Run->When(
	    TEXT("The Query ends"),
	    [Query]()
	    {
		    return Query->IsDone();
	    },
	    [Run, Query, SignedOutAt]()
	    {
		    CheckOutcome(Run->Test, Query->Name, Query->Result->Code, EArtifactOutcome::NotSignedIn);
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("The Query ends at once, %.2f s after the sign-out"), Query->CompletedAt - *SignedOutAt),
		        Query->CompletedAt - *SignedOutAt < 2.0
		    );
		    Run->Test.TestTrue(TEXT("The Query's handle is done"), Query->Handle.IsValid() && Query->Handle->IsDone());
	    },
	    3.0
	);

	Run->Await(
	    Queued,
	    EArtifactOutcome::NotSignedIn,
	    [Run](const FGetCall& Call)
	    {
		    Run->Test.TestEqual(TEXT("The queued Get never ran"), Call.StateOrder(), FString(TEXT("Queued Done")));
	    },
	    3.0
	);
	Run->When(
	    TEXT("The Query not started yet ends"),
	    [LateQuery]()
	    {
		    return LateQuery->IsDone();
	    },
	    [Run, LateQuery]()
	    {
		    CheckOutcome(Run->Test, LateQuery->Name, LateQuery->Result->Code, EArtifactOutcome::NotSignedIn);
		    Run->Test.TestTrue(TEXT("The Query not started yet: its handle is done"), LateQuery->Handle.IsValid() && LateQuery->Handle->IsDone());
	    },
	    3.0
	);

	// Past the 6 s: each request got one callback, and the retry was never sent.
	Run->Pause(
	    7.0,
	    [Run, Get, Queued, Query, LateQuery]()
	    {
		    Run->Test.TestEqual(TEXT("After the sign-out: one OnComplete for the queued Get"), Queued->Completes, 1);
		    Run->Test.TestEqual(TEXT("After the sign-out: the queued Get got nothing after Done"), Queued->StateOrder(), FString(TEXT("Queued Done")));
		    Run->Test.TestEqual(TEXT("After the sign-out: one OnComplete for the Query not started yet"), LateQuery->Completes, 1);
		    // The Query that had not started sent nothing: the one item call is the first Get's.
		    int32 ItemCalls = 0;
		    for (const FArtifactMockRequest& Request : Run->Requests(TEXT("item")))
		    {
			    ItemCalls += Request.Id == ItemA ? 1 : 0;
		    }
		    Run->Test.TestEqual(TEXT("After the sign-out: no request from the Query not started yet"), ItemCalls, 1);
		    Run->Test.TestEqual(TEXT("After the sign-out: one OnComplete for the Get"), Get->Completes, 1);
		    Run->Test.TestEqual(TEXT("After the sign-out: one OnComplete for the Query"), Query->Completes, 1);
		    Run->ExpectRequests(TEXT("After the sign-out"), TEXT("download-info"), TEXT("503"));
		    Run->Test.TestEqual(TEXT("After the sign-out: the host is not asked to sign in"), Run->Account.StartSignInCalls, 0);
	    }
	);
	Run->Finish();
	return true;
}

// Cancel and lifetime

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactCancelInEveryStateTest, "ArtifactDownloader.CancelInEveryState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactCancelInEveryStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	// A retry wait long enough to cancel in.
	UE::ArtifactDownloader::FArtifactLimits Limits = QuickLimits();
	Limits.BackoffFirstSeconds = 5.f;
	Limits.BackoffMaxSeconds = 5.f;
	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("CancelInEveryState"), Limits);
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	// The true bytes of 1.0.0, then an older version at the target for the Gets to leave alone.
	const TSharedRef<TArray<uint8>> Reference = MakeShared<TArray<uint8>>();
	const TSharedRef<FDiskState> Before = MakeShared<FDiskState>();
	Run->Get(TEXT("The file's true bytes"), Run->MakeGet(ItemA, TEXT("1.0.0")), EArtifactOutcome::Ok);
	Run->Then(
	    TEXT("Keep the true bytes"),
	    [Run, Reference]()
	    {
		    *Reference = Run->ReadDisk().Target;
	    }
	);
	Run->Get(TEXT("The older version"), Run->MakeGet(ItemA, TEXT("1.1.0")), EArtifactOutcome::Ok);
	Run->Then(
	    TEXT("Keep the disk state"),
	    [Run, Before]()
	    {
		    *Before = Run->ReadDisk();
	    }
	);

	// The target and record are as before. Any part is the start of the file, whole up to its size.
	const auto CheckDisk = [Run, Reference, Before](const FString& Name)
	{
		Run->Then(
		    Name + TEXT(": check the disk"),
		    [Run, Reference, Before, Name]()
		    {
			    Run->Test.TestTrue(*(Name + TEXT(": the target and record are as before")), Run->ReadDisk() == *Before);
			    TArray<uint8> Part;
			    const FString PartFile = Run->PartPath(ItemA, TEXT("1.0.0"));
			    if (FPaths::FileExists(PartFile))
			    {
				    const bool bIsStart = FFileHelper::LoadFileToArray(Part, *PartFile) && Part.Num() <= Reference->Num()
				                       && FMemory::Memcmp(Part.GetData(), Reference->GetData(), Part.Num()) == 0;
				    Run->Test.TestTrue(*FString::Printf(TEXT("%s: the part is the first %d bytes of the file"), *Name, Part.Num()), bIsStart);
			    }
		    }
		);
	};

	// Starts a Get of 1.0.0, cancels it once IsThere says so. Nothing may follow.
	const auto CancelWhen = [Run, CheckDisk](const TCHAR* Name, const FString& Faults, TFunction<bool(const FGetCall&)> IsThere)
	{
		Run->SetConfig(MockConfig(Faults));
		const TSharedRef<FGetCall> Call = Run->StartGet(Name, Run->MakeGet(ItemA, TEXT("1.0.0")));
		const TSharedRef<int32> Callbacks = MakeShared<int32>(0);
		Run->When(
		    FString(Name) + TEXT(": cancel"),
		    [Call, IsThere = MoveTemp(IsThere)]()
		    {
			    return Call->IsDone() || IsThere(*Call);
		    },
		    [Run, Call, Callbacks]()
		    {
			    CancelNow(*Run, *Call, *Callbacks);
		    }
		);
		// Longer than the slow item call and the retry wait: a Get that went on would show.
		Run->CheckNoCallbackSince(Call, Callbacks, 6.0);
		CheckDisk(Name);
		return Call;
	};

	// Queued, behind a slow Get. Then that Get, in Downloading.
	Run->SetConfig(MockConfig(TEXT("{'call':'storage','bytesPerSecond':50000}")));
	const TSharedRef<FGetCall> Running = Run->StartGet(TEXT("Downloading"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<FGetCall> Waiting = Run->StartGet(TEXT("Queued"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<int32> WaitingCallbacks = MakeShared<int32>(0);
	const TSharedRef<int32> RunningCallbacks = MakeShared<int32>(0);
	Run->When(
	    TEXT("Queued: cancel"),
	    [Waiting]()
	    {
		    return Waiting->IsDone() || Waiting->IsIn(EArtifactDownloaderState::Queued);
	    },
	    [Run, Waiting, WaitingCallbacks]()
	    {
		    CancelNow(*Run, *Waiting, *WaitingCallbacks);
	    }
	);
	Run->CheckNoCallbackSince(Waiting, WaitingCallbacks);
	Run->When(
	    TEXT("Downloading: cancel"),
	    [Running]()
	    {
		    return Running->IsDone() || IsMidDownload(*Running);
	    },
	    [Run, Running, Waiting, RunningCallbacks]()
	    {
		    Run->Test.TestEqual(TEXT("Queued: it only ever was Queued"), Waiting->StateOrder(), FString(TEXT("Queued")));
		    CancelNow(*Run, *Running, *RunningCallbacks);
	    }
	);
	Run->CheckNoCallbackSince(Running, RunningCallbacks);
	CheckDisk(TEXT("Downloading"));
	Run->Then(
	    TEXT("Downloading: the part"),
	    [Run]()
	    {
		    const int64 PartSize = Run->PartSize(ItemA, TEXT("1.0.0"));
		    Run->Test.TestTrue(*FString::Printf(TEXT("Downloading: the part is kept, %lld bytes"), PartSize), PartSize > 0 && PartSize < FileSize);
	    }
	);

	// FetchingLink: item info is slow.
	CancelWhen(
	    TEXT("FetchingLink"),
	    FString::Printf(TEXT("{'call':'item','id':'%s','delay':3}"), ItemA),
	    [](const FGetCall& Call)
	    {
		    return Call.IsIn(EArtifactDownloaderState::FetchingLink);
	    }
	);

	// WaitingToRetry: storage closes the connection, and the wait is 4 to 5 s.
	const TSharedRef<FGetCall> Retrying = CancelWhen(
	    TEXT("WaitingToRetry"),
	    TEXT("{'call':'storage','drop':true}"),
	    [](const FGetCall& Call)
	    {
		    return Call.IsIn(EArtifactDownloaderState::WaitingToRetry);
	    }
	);
	Run->Then(
	    TEXT("WaitingToRetry: the wait"),
	    [Run, Retrying]()
	    {
		    if (Retrying->IsIn(EArtifactDownloaderState::WaitingToRetry))
		    {
			    const float Wait = Retrying->Progress.Last().RetryInSeconds;
			    Run->Test.TestTrue(*FString::Printf(TEXT("WaitingToRetry: RetryInSeconds is 4 to 5 s, saw %.3f"), Wait), IsJitteredWait(Wait, 5.f));
		    }
	    }
	);

	// Verifying: cancelled inside its progress call. The part is whole by then.
	Run->SetConfig(MockConfig());
	const TSharedRef<FGetCall> Verifying = Run->StartGet(TEXT("Verifying"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<int32> VerifyingCallbacks = MakeShared<int32>(0);
	Verifying->OnProgressHook = [VerifyingCallbacks](FGetCall& Call, const FArtifactProgress& Progress)
	{
		if (Progress.State == EArtifactDownloaderState::Verifying && !Call.Handle->IsDone())
		{
			Call.Handle->Cancel();
			*VerifyingCallbacks = Call.Callbacks();
		}
	};
	Run->When(
	    TEXT("Verifying: cancelled"),
	    [Verifying]()
	    {
		    return Verifying->IsDone() || (Verifying->Handle.IsValid() && Verifying->Handle->IsDone());
	    }
	);
	Run->CheckNoCallbackSince(Verifying, VerifyingCallbacks);
	CheckDisk(TEXT("Verifying"));
	Run->Then(
	    TEXT("Verifying: the part"),
	    [Run, Verifying]()
	    {
		    Run->Test.TestTrue(TEXT("Verifying: the last state seen is Verifying"), Verifying->IsIn(EArtifactDownloaderState::Verifying));
		    Run->Test.TestEqual(TEXT("Verifying: the whole part is kept"), Run->PartSize(ItemA, TEXT("1.0.0")), FileSize);
		    Run->Mock.ClearRequests();
	    }
	);

	// The next Get checks the part again and needs no download.
	Run->Get(
	    TEXT("The next Get"),
	    Run->MakeGet(ItemA, TEXT("1.0.0")),
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Call)
	    {
		    Run->ExpectRequests(Call.Name, TEXT("storage"), TEXT(""));
		    Run->Test.TestTrue(TEXT("The next Get: it verifies the part"), Call.SawState(EArtifactDownloaderState::Verifying));
		    Run->CheckRecord(Call.Name, ItemA, TEXT("1.0.0"), FileSize);

		    // After the end, Cancel does nothing.
		    Call.Handle->Cancel();
		    Call.Handle->Cancel();
		    Run->Test.TestEqual(TEXT("The next Get: Cancel after the end changes nothing"), Call.Completes, 1);
	    }
	);
	Run->CheckTargetHash(TEXT("The next Get"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactCancelWhileFinishingCompletesTest,
    "ArtifactDownloader.CancelWhileFinishingCompletes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactCancelWhileFinishingCompletesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("CancelWhileFinishing"));
	if (!Run->Start(MockConfig()))
	{
		return false;
	}
	Run->Get(TEXT("The older version"), Run->MakeGet(ItemA, TEXT("1.1.0")), EArtifactOutcome::Ok);

	// Finishing is one step on the game thread: the only place to cancel in it is its progress call.
	const TSharedRef<FGetCall> Call = Run->StartGet(TEXT("Cancelled in Finishing"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<int32> Callbacks = MakeShared<int32>(0);
	Call->OnProgressHook = [Callbacks](FGetCall& Seen, const FArtifactProgress& Progress)
	{
		if (Progress.State == EArtifactDownloaderState::Finishing && !Seen.Handle->IsDone())
		{
			Seen.Handle->Cancel();
			*Callbacks = Seen.Callbacks();
		}
	};
	Run->When(
	    TEXT("Cancelled in Finishing: cancelled"),
	    [Call]()
	    {
		    return Call->IsDone() || (Call->Handle.IsValid() && Call->Handle->IsDone());
	    }
	);
	Run->CheckNoCallbackSince(Call, Callbacks);
	Run->Then(
	    TEXT("Cancelled in Finishing: the disk"),
	    [Run, Call]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestTrue(TEXT("Cancelled in Finishing: the last state seen is Finishing"), Call->IsIn(EArtifactDownloaderState::Finishing));

		    // The swap completed.
		    Run->CheckRecord(TEXT("Cancelled in Finishing"), ItemA, TEXT("1.0.0"), FileSize);
		    Test.TestEqual(
		        TEXT("Cancelled in Finishing: GetLocalVersion is the new version"), Run->LocalVersion(ItemA).Get(FString()), FString(TEXT("1.0.0"))
		    );
		    Test.TestFalse(TEXT("Cancelled in Finishing: no part file remains"), Run->HasAnyPart());
	    }
	);
	Run->CheckTargetHash(TEXT("Cancelled in Finishing"), ItemA, TEXT("1.0.0"));

	// Cancel inside the Done progress call. The version is on disk, so this Get touches nothing.
	const TSharedRef<FGetCall> InDone = MakeShared<FGetCall>();
	InDone->Name = TEXT("Cancelled in Done");
	const TSharedRef<FGetCall> Behind = MakeShared<FGetCall>();
	Behind->Name = TEXT("The Get behind it");
	const TSharedRef<int32> InDoneCallbacks = MakeShared<int32>(0);
	const TSharedRef<FDiskState> Before = MakeShared<FDiskState>();
	InDone->OnProgressHook = [InDoneCallbacks](FGetCall& Seen, const FArtifactProgress& Progress)
	{
		if (Progress.State == EArtifactDownloaderState::Done && !Seen.Handle->IsDone())
		{
			Seen.Handle->Cancel();
			*InDoneCallbacks = Seen.Callbacks();
		}
	};
	Run->Then(
	    TEXT("Cancelled in Done: start both"),
	    [Run, InDone, Behind, Before]()
	    {
		    // In one step, so the second is queued behind the first.
		    *Before = Run->ReadDisk();
		    Run->BeginGet(InDone, Run->MakeGet(ItemA, TEXT("1.0.0")));
		    Run->BeginGet(Behind, Run->MakeGet(ItemA, TEXT("1.0.0")));
	    }
	);
	Run->When(
	    TEXT("Cancelled in Done: cancelled"),
	    [InDone]()
	    {
		    return InDone->IsDone() || (InDone->Handle.IsValid() && InDone->Handle->IsDone());
	    }
	);
	Run->Await(
	    Behind,
	    EArtifactOutcome::Ok,
	    [Run, InDone](const FGetCall& Call)
	    {
		    // It waited, then started once the cancelled Get was out of the queue.
		    Run->Test.TestEqual(TEXT("The Get behind it: queued, then from the record"), Call.StateOrder(), FString(TEXT("Queued Done")));
		    Run->Test.TestEqual(TEXT("Cancelled in Done: Done is the only state seen"), InDone->StateOrder(), FString(TEXT("Done")));
	    }
	);
	Run->CheckNoCallbackSince(InDone, InDoneCallbacks);
	Run->Then(
	    TEXT("Cancelled in Done: the disk"),
	    [Run, Before]()
	    {
		    Run->Test.TestTrue(TEXT("Cancelled in Done: the target and record are as before"), Run->ReadDisk() == *Before);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactGetsQueueOnOneTargetTest, "ArtifactDownloader.GetsQueueOnOneTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactGetsQueueOnOneTargetTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("GetsQueue"));
	if (!Run->Start(MockConfig(SlowStream)))
	{
		return false;
	}

	// B waited as Queued, and went on only after A's OnComplete.
	const auto CheckWaited = [Run](const FGetCall& Earlier, const FGetCall& Later)
	{
		FAutomationTestBase& Test = Run->Test;
		Test.TestTrue(
		    *(Later.Name + TEXT(": its first progress call is Queued")),
		    !Later.Progress.IsEmpty() && Later.Progress[0].State == EArtifactDownloaderState::Queued
		);
		Test.TestFalse(*(Earlier.Name + TEXT(": the first Get never was Queued")), Earlier.SawState(EArtifactDownloaderState::Queued));
		for (int32 Index = 0; Index < Later.Progress.Num(); ++Index)
		{
			if (Later.Progress[Index].State != EArtifactDownloaderState::Queued)
			{
				Test.TestTrue(*(Later.Name + TEXT(": it stays Queued until the first Get ends")), Later.ProgressTimes[Index] >= Earlier.CompletedAt);
				break;
			}
		}
	};

	// Item A, then item B to the same path while A runs.
	const TSharedRef<FGetCall> GetA = Run->StartGet(TEXT("Item A"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<FGetCall> GetB = Run->StartGet(TEXT("Item B on the same path"), Run->MakeGet(ItemB, TEXT("2.0.0")));
	Run->Await(GetA, EArtifactOutcome::Ok, nullptr, 30.0);
	Run->Await(
	    GetB,
	    EArtifactOutcome::Ok,
	    [Run, GetA, CheckWaited](const FGetCall& Call)
	    {
		    CheckWaited(*GetA, Call);

		    // The target and record hold B.
		    Run->CheckRecord(Call.Name, ItemB, TEXT("2.0.0"), FileSize);
		    Run->Test.TestFalse(TEXT("Item B: the record is no longer for item A"), Run->LocalVersion(ItemA).IsSet());
		    Run->Test.TestFalse(TEXT("Item B: no part file remains"), Run->HasAnyPart());
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("Item B on the same path"), ItemB, TEXT("2.0.0"));

	// The same Get twice, exact: the second waits, then ends Ok from the record with no network.
	const FString ExactTarget = Run->Folder.Folder / TEXT("Exact.bin");
	Run->SetConfig(MockConfig(SlowStream));
	const TSharedRef<FGetCall> ExactFirst = Run->StartGet(TEXT("Exact, first"), Run->MakeGet(ItemA, TEXT("1.0.0"), ExactTarget));
	const TSharedRef<FGetCall> ExactSecond = Run->StartGet(TEXT("Exact, second"), Run->MakeGet(ItemA, TEXT("1.0.0"), ExactTarget));
	Run->Await(ExactFirst, EArtifactOutcome::Ok, nullptr, 30.0);
	Run->Await(
	    ExactSecond,
	    EArtifactOutcome::Ok,
	    [Run, ExactFirst, CheckWaited](const FGetCall& Call)
	    {
		    CheckWaited(*ExactFirst, Call);
		    Run->Test.TestEqual(TEXT("Exact, second: from the record"), Call.StateOrder(), FString(TEXT("Queued Done")));
		    Run->ExpectRequests(TEXT("Exact, twice"), TEXT("download-info"), TEXT("200"));
		    Run->ExpectRequests(TEXT("Exact, twice"), TEXT("storage"), TEXT("200"));
	    },
	    30.0
	);

	// The same Get twice, a range: the second asks the service, then ends Ok with no download.
	const FString RangeTarget = Run->Folder.Folder / TEXT("Range.bin");
	Run->SetConfig(MockConfig(SlowStream));
	const TSharedRef<FGetCall> RangeFirst = Run->StartGet(TEXT("Range, first"), Run->MakeGet(ItemA, TEXT("^1.0.0"), RangeTarget));
	const TSharedRef<FGetCall> RangeSecond = Run->StartGet(TEXT("Range, second"), Run->MakeGet(ItemA, TEXT("^1.0.0"), RangeTarget));
	Run->Await(RangeFirst, EArtifactOutcome::Ok, nullptr, 30.0);
	Run->Await(
	    RangeSecond,
	    EArtifactOutcome::Ok,
	    [Run, RangeFirst, CheckWaited](const FGetCall& Call)
	    {
		    CheckWaited(*RangeFirst, Call);
		    Run->Test.TestEqual(TEXT("Range, second: the picked version"), Call.Outcome->Version, FString(TEXT("1.2.1")));
		    Run->Test.TestFalse(TEXT("Range, second: no download"), Call.SawState(EArtifactDownloaderState::Downloading));
		    Run->ExpectRequests(TEXT("Range, twice"), TEXT("download-info"), TEXT("200 200"));
		    Run->ExpectRequests(TEXT("Range, twice"), TEXT("storage"), TEXT("200"));
	    },
	    30.0
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactGoneCallerGetsNoCallbackTest, "ArtifactDownloader.GoneCallerGetsNoCallback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactGoneCallerGetsNoCallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("GoneCaller"));
	if (!Run->Start(MockConfig(SlowStream)))
	{
		return false;
	}

	// The caller binds with BindSP and holds no handle.
	const TSharedRef<FGoneCaller::FSeen> Seen = MakeShared<FGoneCaller::FSeen>();
	const TSharedRef<TSharedPtr<FGoneCaller>> Caller = MakeShared<TSharedPtr<FGoneCaller>>(MakeShared<FGoneCaller>(Seen));
	Run->Then(
	    TEXT("The caller's Get"),
	    [Run, Caller]()
	    {
		    FArtifactGetRequest Request = Run->MakeGet(ItemA, TEXT("1.0.0"));
		    Request.OnProgress.BindSP(Caller->ToSharedRef(), &FGoneCaller::OnProgress);
		    Request.OnComplete.BindSP(Caller->ToSharedRef(), &FGoneCaller::OnComplete);
		    TSharedPtr<FArtifactRequestHandle> Handle;
		    if (!Run->Subsystem->GetItem(Request, Handle))
		    {
			    Run->Fail(TEXT("GetItem refused the caller's request."));
		    }
	    }
	);

	// Another caller's Get waits behind it.
	const FString SecondTarget = Run->Folder.Folder / TEXT("Second.bin");
	const TSharedRef<FGetCall> Next = Run->StartGet(TEXT("The next queued Get"), Run->MakeGet(ItemB, TEXT("2.0.0"), SecondTarget));

	const TSharedRef<int32> ProgressAtDestroy = MakeShared<int32>(0);
	Run->When(
	    TEXT("Destroy the caller mid-download"),
	    [Seen]()
	    {
		    return Seen->bMidDownload || Seen->Completes > 0;
	    },
	    [Run, Caller, Seen, ProgressAtDestroy]()
	    {
		    Run->Test.TestEqual(TEXT("The caller's Get still runs when the caller goes"), Seen->Completes, 0);
		    Caller->Reset();
		    *ProgressAtDestroy = Seen->Progress;
	    }
	);
	Run->Await(
	    Next,
	    EArtifactOutcome::Ok,
	    [Run, Seen, ProgressAtDestroy, SecondTarget](const FGetCall& Call)
	    {
		    FAutomationTestBase& Test = Run->Test;
		    Test.TestEqual(TEXT("Gone caller: no OnComplete"), Seen->Completes, 0);
		    Test.TestEqual(TEXT("Gone caller: no progress after it went"), Seen->Progress, *ProgressAtDestroy);

		    // The Get ran to its end and the file is written.
		    Run->CheckRecord(TEXT("Gone caller"), ItemA, TEXT("1.0.0"), FileSize);
		    Test.TestFalse(TEXT("Gone caller: no part file remains"), Run->HasAnyPart());

		    // The next Get started after it.
		    Test.TestTrue(TEXT("The next queued Get waited"), Call.SawState(EArtifactDownloaderState::Queued));
		    Run->CheckRecord(Call.Name, ItemB, TEXT("2.0.0"), FileSize, SecondTarget);
	    },
	    30.0
	);
	Run->CheckTargetHash(TEXT("Gone caller"), ItemA, TEXT("1.0.0"));
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDroppedHandleDoesNotCancelTest,
    "ArtifactDownloader.DroppedHandleDoesNotCancel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDroppedHandleDoesNotCancelTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("DroppedHandle"));
	if (!Run->Start(MockConfig(SlowStream)))
	{
		return false;
	}

	const TSharedRef<FGetCall> Call = Run->StartGet(TEXT("A Get with no handle"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	Run->When(
	    TEXT("Drop the handle mid-download"),
	    [Call]()
	    {
		    return Call->IsDone() || IsMidDownload(*Call);
	    },
	    [Run, Call]()
	    {
		    Run->Test.TestFalse(TEXT("A Get with no handle: still running when the handle goes"), Call->IsDone());
		    Call->Handle.Reset();
	    }
	);
	Run->Await(
	    Call,
	    EArtifactOutcome::Ok,
	    [Run](const FGetCall& Done)
	    {
		    Run->CheckRecord(Done.Name, ItemA, TEXT("1.0.0"), FileSize);
	    },
	    30.0
	);
	Run->Pause(
	    1.0,
	    [Run, Call]()
	    {
		    Run->Test.TestEqual(TEXT("A Get with no handle: OnComplete fired once"), Call->Completes, 1);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactShutdownGivesNoCallbackTest, "ArtifactDownloader.ShutdownGivesNoCallback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactShutdownGivesNoCallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloader::SubsystemTestPrivate;

	const TSharedRef<FGetTestRun> Run = MakeShared<FGetTestRun>(*this, TEXT("Shutdown"));

	// A slow item call for the Query, a slow stream for the Get.
	if (!Run->Start(MockConfig(FString::Printf(TEXT("{'call':'item','id':'%s','delay':5},%s"), ItemB, SlowStream))))
	{
		return false;
	}
	Run->LearnFile(ItemA, TEXT("1.0.0"));

	// One Get downloading, one queued, one Query in flight.
	const TSharedRef<FGetCall> Running = Run->StartGet(TEXT("A running Get"), Run->MakeGet(ItemA, TEXT("1.0.0")));
	const TSharedRef<FGetCall> Waiting = Run->StartGet(TEXT("A queued Get"), Run->MakeGet(ItemA, TEXT("1.1.0"), Run->Folder.Folder / TEXT("Second.bin")));
	const TSharedRef<FQueryCall> Query = MakeShared<FQueryCall>();
	Query->Name = TEXT("A Query in flight");
	Run->Then(
	    TEXT("Start the Query"),
	    [Run, Query]()
	    {
		    Run->BeginQuery(Query, ItemB, Run->Folder.Folder / TEXT("Other.bin"));
	    }
	);

	const TSharedRef<int32> RunningCallbacks = MakeShared<int32>(0);
	const TSharedRef<int32> WaitingCallbacks = MakeShared<int32>(0);
	Run->When(
	    TEXT("Shut down mid-download"),
	    [Running]()
	    {
		    return Running->IsDone() || IsMidDownload(*Running);
	    },
	    [Run, Running, Waiting, RunningCallbacks, WaitingCallbacks]()
	    {
		    Run->Test.TestFalse(TEXT("A running Get: still running at the shutdown"), Running->IsDone());
		    Run->Shutdown();
		    *RunningCallbacks = Running->Callbacks();
		    *WaitingCallbacks = Waiting->Callbacks();
	    }
	);
	Run->CheckNoCallbackSince(Running, RunningCallbacks, 2.0);
	Run->CheckNoCallbackSince(Waiting, WaitingCallbacks, 0.1);
	Run->Then(
	    TEXT("After the shutdown"),
	    [Run, Query]()
	    {
		    Run->Test.TestEqual(TEXT("After the shutdown: no callback for the Query"), Query->Completes, 0);
		    Run->Test.TestTrue(TEXT("After the shutdown: the Query's handle is done"), Query->Handle.IsValid() && Query->Handle->IsDone());

		    // The part is closed and kept, so the next editor session resumes.
		    const int64 PartSize = Run->PartSize(ItemA, TEXT("1.0.0"));
		    Run->Test.TestTrue(*FString::Printf(TEXT("After the shutdown: the part is kept, %lld bytes"), PartSize), PartSize > 0 && PartSize < FileSize);
		    Run->Test.TestFalse(TEXT("After the shutdown: no target"), FPaths::FileExists(Run->Folder.Target));
	    }
	);
	Run->Finish();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
