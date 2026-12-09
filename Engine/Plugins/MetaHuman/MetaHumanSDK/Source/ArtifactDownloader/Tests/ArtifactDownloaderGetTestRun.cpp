// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactDownloaderGetTestRun.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"

#include "ArtifactDownloaderCommon.h"

namespace UE::ArtifactDownloader::Tests
{
namespace GetTestRunPrivate
{
/** A secret, or any part of a storage link. */
bool LooksSecret(const FString& Text)
{
	return HasSecret(Text) || Text.Contains(TEXT("/storage/"));
}

FString FileKey(const FString& ItemId, const FString& Version)
{
	return ItemId + TEXT("/") + Version;
}

FString StateName(const EArtifactDownloaderState State)
{
	return StaticEnum<EArtifactDownloaderState>()->GetNameStringByValue(static_cast<int64>(State));
}
} // namespace GetTestRunPrivate

FArtifactLimits QuickLimits(const int32 ServiceCallRetries)
{
	FArtifactLimits Limits;
	Limits.ServiceCallRetries = ServiceCallRetries;
	Limits.AttemptsWithoutProgress = 3;
	Limits.BackoffFirstSeconds = 0.2f;
	Limits.BackoffMaxSeconds = 0.5f;
	return Limits;
}

FString MockConfig(const FString& Faults, const FString& Accepted, const TCHAR* RangePick)
{
	// Not in version order: a Query lists them as the service does.
	const FString ThreeFiles = FString::Printf(
	    TEXT("[{'version':'1.0.0','size':%lld},{'version':'1.2.1','labels':['LIVE'],'size':%lld},{'version':'1.1.0','size':%lld}]"), FileSize, LiveSize, SmallSize
	);

	FString Items;
	Items += FString::Printf(TEXT("'%s':{'ranges':{'^1.0.0':'%s','^9.0.0':null},'files':%s},"), ItemA, RangePick, *ThreeFiles);
	Items += FString::Printf(TEXT("'%s':{'files':[{'version':'2.0.0','labels':['LIVE'],'size':%lld}]},"), ItemB, FileSize);
	Items += FString::Printf(TEXT("'%s':{'agreements':['eula'],'files':%s},"), ItemLicensed, *ThreeFiles);
	Items += FString::Printf(TEXT("'%s':{'agreements':['eula','terms'],'files':[{'version':'1.0.0','size':%lld}]},"), ItemTwoAgreements, FileSize);
	Items += FString::Printf(TEXT("'%s':{'files':[{'version':'0.1.0','size':%lld}]}"), ItemNotLive, FileSize);

	const FString Agreements =
	    FString::Printf(TEXT("'eula':{'version':%d,'body':'%s'},'terms':{'version':%d,'body':'%s'}"), EulaVersion, EulaText, TermsVersion, TermsText);

	return Json(FString::Printf(TEXT("{'items':{%s},'agreements':{%s},'accepted':{%s},'faults':[%s]}"), *Items, *Agreements, *Accepted, *Faults));
}

bool IsJitteredWait(const float Seen, const float PageSeconds)
{
	const float Slack = 0.01f;
	return Seen >= PageSeconds * 0.8f - Slack && Seen <= PageSeconds + Slack;
}

bool FGetCall::SawState(const EArtifactDownloaderState State) const
{
	return FirstIndexOf(State) != INDEX_NONE;
}

bool FGetCall::IsIn(const EArtifactDownloaderState State) const
{
	return !Progress.IsEmpty() && Progress.Last().State == State;
}

int64 FGetCall::BytesDone() const
{
	return Progress.IsEmpty() ? 0 : Progress.Last().BytesDone;
}

int32 FGetCall::MaxAttempt() const
{
	int32 Highest = 0;
	for (const FArtifactProgress& Entry : Progress)
	{
		Highest = FMath::Max(Highest, Entry.Attempt);
	}
	return Highest;
}

int32 FGetCall::FirstIndexOf(const EArtifactDownloaderState State) const
{
	return Progress.IndexOfByPredicate(
	    [State](const FArtifactProgress& Entry)
	    {
		    return Entry.State == State;
	    }
	);
}

FString FGetCall::StateOrder() const
{
	FString Order;
	for (int32 Index = 0; Index < Progress.Num(); ++Index)
	{
		if (Index == 0 || Progress[Index].State != Progress[Index - 1].State)
		{
			Order += (Order.IsEmpty() ? TEXT("") : TEXT(" ")) + GetTestRunPrivate::StateName(Progress[Index].State);
		}
	}
	return Order;
}

EArtifactOutcome FGetCall::Code() const
{
	return Outcome.IsSet() ? Outcome->Code : EArtifactOutcome::InternalError;
}

bool FDiskState::operator==(const FDiskState& Other) const
{
	return bTarget == Other.bTarget && Target == Other.Target && bRecord == Other.bRecord && RecordItem == Other.RecordItem
	    && RecordVersion == Other.RecordVersion && RecordSha256 == Other.RecordSha256 && RecordSize == Other.RecordSize;
}

FGetTestRun::FGetTestRun(FAutomationTestBase& InTest, const TCHAR* FolderName, const FArtifactLimits& InLimits)
    : FTestRun(InTest, InLimits)
    , Folder(FolderName)
{
}

FGetTestRun::~FGetTestRun()
{
	// The subsystem before the folder and the mock. This waits for the hash worker.
	VerifyHandle.CancelAndWait();
	Shutdown();
	Subsystem.Reset();
}

bool FGetTestRun::Start(const FString& ConfigJson, const EGetTestHost Host, const FString& Token)
{
	// The run's own client always has the token: it reads sizes and hashes for the checks.
	if (!StartMock(ConfigJson, FixedToken(SecretToken)))
	{
		return false;
	}

	Account.bSignedIn = Host == EGetTestHost::SignedIn;
	HostAccount = Host == EGetTestHost::None ? nullptr : &Account;
	ServiceUrl = Mock.GetBaseUrl();

	// Weak: the run may go first.
	const TWeakPtr<FGetTestRun> WeakRun = SharedThis(this);
	Subsystem.Reset(
	    FSubsystemTestHook::Make(
	        [WeakRun]() -> IEditorAccount*
	        {
		        const TSharedPtr<FGetTestRun> Pinned = WeakRun.Pin();
		        return Pinned.IsValid() ? Pinned->HostAccount : nullptr;
	        },
	        [WeakRun](FString& OutUrl)
	        {
		        const TSharedPtr<FGetTestRun> Pinned = WeakRun.Pin();
		        if (!Pinned.IsValid() || Pinned->ServiceUrl.IsEmpty())
		        {
			        return false;
		        }
		        OutUrl = Pinned->ServiceUrl;
		        return true;
	        },
	        [WeakRun, Token]()
	        {
		        const TSharedPtr<FGetTestRun> Pinned = WeakRun.Pin();
		        if (Pinned.IsValid())
		        {
			        ++Pinned->TokenReads;
		        }
		        return Token;
	        }
	    )
	);
	if (!Subsystem.IsValid())
	{
		Fail(TEXT("The test hook made no subsystem."));
		return false;
	}
	return true;
}

void FGetTestRun::Shutdown()
{
	if (!bShutDown && Subsystem.IsValid())
	{
		bShutDown = true;
		Subsystem->Deinitialize();
	}
}

void FGetTestRun::SetConfig(const FString& ConfigJson)
{
	Then(
	    TEXT("Set the mock's config"),
	    [this, ConfigJson]()
	    {
		    if (!Mock.SetConfigJson(ConfigJson))
		    {
			    Fail(TEXT("The mock server refused the config."));
		    }
		    Mock.ClearRequests();
	    }
	);
}

void FGetTestRun::ClearRequests()
{
	Then(
	    TEXT("Forget the requests"),
	    [this]()
	    {
		    Mock.ClearRequests();
	    }
	);
}

void FGetTestRun::StopMock()
{
	Then(
	    TEXT("Stop the mock"),
	    [this]()
	    {
		    Mock.Stop();
	    }
	);
}

void FGetTestRun::When(const FString& Name, TFunction<bool()> Condition, TFunction<void()> Do, const double TimeoutSeconds)
{
	Step(Name, nullptr, MoveTemp(Condition), MoveTemp(Do), TimeoutSeconds);
}

TSharedRef<FGetCall> FGetTestRun::Get(
    const FString& Name, const FArtifactGetRequest& Request, const EArtifactOutcome Expected, TFunction<void(const FGetCall&)> Check, const double TimeoutSeconds
)
{
	const TSharedRef<FGetCall> Call = StartGet(Name, Request);
	Await(Call, Expected, MoveTemp(Check), TimeoutSeconds);
	return Call;
}

TSharedRef<FGetCall> FGetTestRun::StartGet(const FString& Name, const FArtifactGetRequest& Request)
{
	const TSharedRef<FGetCall> Call = MakeShared<FGetCall>();
	Call->Name = Name;
	Then(
	    Name + TEXT(": start"),
	    [this, Call, Request]()
	    {
		    BeginGet(Call, Request);
	    }
	);
	return Call;
}

void FGetTestRun::Await(const TSharedRef<FGetCall>& Call, const EArtifactOutcome Expected, TFunction<void(const FGetCall&)> Check, const double TimeoutSeconds)
{
	Step(
	    Call->Name,
	    nullptr,
	    [Call]()
	    {
		    return Call->IsDone();
	    },
	    [this, Call, Expected, Check = MoveTemp(Check)]()
	    {
		    const FString& Name = Call->Name;
		    const FString Seen = FString::Printf(TEXT("%s (%s; states %s)"), *Name, *Call->Outcome->Detail, *Call->StateOrder());
		    CheckOutcome(Test, Seen, Call->Code(), Expected);
		    Test.TestEqual(*(Name + TEXT(": OnComplete fired once")), Call->Completes, 1);
		    Test.TestTrue(*(Name + TEXT(": the last progress call is Done")), Call->IsIn(EArtifactDownloaderState::Done));
		    int32 DoneCalls = 0;
		    for (const FArtifactProgress& Entry : Call->Progress)
		    {
			    DoneCalls += Entry.State == EArtifactDownloaderState::Done ? 1 : 0;
		    }
		    Test.TestEqual(*(Name + TEXT(": one Done progress call")), DoneCalls, 1);
		    if (Call->Handle.IsValid())
		    {
			    Test.TestTrue(*(Name + TEXT(": the handle is done")), Call->Handle->IsDone());
			    Test.TestTrue(*(Name + TEXT(": RequestId matches the handle")), Call->Outcome->RequestId == Call->Handle->GetRequestId());
		    }
		    Test.TestFalse(*(Name + TEXT(": Message is not empty")), Call->Outcome->Message.IsEmpty());
		    if (Check)
		    {
			    Check(*Call);
		    }
	    },
	    TimeoutSeconds
	);
}

TSharedRef<FQueryCall> FGetTestRun::Query(
    const FString& Name,
    const FString& ItemId,
    const FString& TargetPath,
    const EArtifactOutcome Expected,
    TFunction<void(const FArtifactQueryResult&)> Check,
    const double TimeoutSeconds
)
{
	const TSharedRef<FQueryCall> Call = MakeShared<FQueryCall>();
	Call->Name = Name;
	Step(
	    Name,
	    [this, Call, ItemId, TargetPath]()
	    {
		    BeginQuery(Call, ItemId, TargetPath);
	    },
	    [Call]()
	    {
		    return Call->IsDone();
	    },
	    [this, Call, Expected, Check = MoveTemp(Check)]()
	    {
		    const FString& Name = Call->Name;
		    CheckOutcome(Test, Name, Call->Result->Code, Expected);
		    Test.TestEqual(*(Name + TEXT(": OnComplete fired once")), Call->Completes, 1);
		    Test.TestTrue(*(Name + TEXT(": the handle is done")), Call->Handle.IsValid() && Call->Handle->IsDone());
		    Test.TestFalse(*(Name + TEXT(": Message is not empty")), Call->Result->Message.IsEmpty());
		    if (Check)
		    {
			    Check(Call->Result.GetValue());
		    }
	    },
	    TimeoutSeconds
	);
	return Call;
}

void FGetTestRun::LearnFile(const FString& ItemId, const FString& Version)
{
	const TSharedRef<bool> bReplied = MakeShared<bool>(false);
	Step(
	    FString::Printf(TEXT("Learn %s %s"), *ItemId, *Version),
	    [this, bReplied, ItemId, Version]()
	    {
		    const TWeakPtr<FGetTestRun> WeakRun = SharedThis(this);
		    Service->FetchItemInfo(
		        ItemId,
		        FOnArtifactItemInfo::CreateLambda(
		            [WeakRun, bReplied, ItemId, Version](const FArtifactItemInfoResult& Result)
		            {
			            const TSharedPtr<FGetTestRun> Pinned = WeakRun.Pin();
			            const FArtifactItemInfo* const Info = Result.TryGetValue();
			            if (Pinned.IsValid() && Info != nullptr)
			            {
				            for (const FArtifactFileInfo& File : Info->Files)
				            {
					            if (File.Version == Version)
					            {
						            Pinned->Files.Add(GetTestRunPrivate::FileKey(ItemId, Version), File);
					            }
				            }
			            }
			            *bReplied = true;
		            }
		        )
		    );
	    },
	    [bReplied]()
	    {
		    return *bReplied;
	    },
	    [this, ItemId, Version]()
	    {
		    if (!Files.Contains(GetTestRunPrivate::FileKey(ItemId, Version)))
		    {
			    Fail(FString::Printf(TEXT("The mock's item info does not list %s %s."), *ItemId, *Version));
		    }
		    Mock.ClearRequests();
	    },
	    StepTimeoutSeconds
	);
}

void FGetTestRun::WritePart(const FString& ItemId, const FString& Version, const int64 Bytes, const FString& TargetPath)
{
	Then(
	    TEXT("Write a part"),
	    [this, ItemId, Version, Bytes, TargetPath]()
	    {
		    const FString Part = PartPath(ItemId, Version, TargetPath);
		    if (Part.IsEmpty())
		    {
			    return;
		    }
		    IFileManager::Get().Delete(*Part, false, true, true);
		    if (Bytes > 0)
		    {
			    TArray<uint8> Filler;
			    Filler.Init(0x41, static_cast<int32>(Bytes));
			    if (!FFileHelper::SaveArrayToFile(Filler, *Part))
			    {
				    Fail(TEXT("Could not write the part."));
			    }
		    }
	    }
	);
}

void FGetTestRun::CheckTargetHash(const FString& Name, const FString& ItemId, const FString& Version, const FString& TargetPath)
{
	LearnFile(ItemId, Version);

	struct FVerifyState
	{
		TOptional<FArtifactError> Error;
		bool bDone = false;
	};
	const TSharedRef<FVerifyState> State = MakeShared<FVerifyState>();
	Step(
	    Name,
	    [this, State, ItemId, Version, TargetPath]()
	    {
		    const FArtifactFileInfo* const File = Files.Find(GetTestRunPrivate::FileKey(ItemId, Version));
		    if (File == nullptr)
		    {
			    Fail(TEXT("The file was not learned."));
			    return;
		    }
		    VerifyHandle = FArtifactDownloaderEngine::VerifyAsync(
		        TargetOr(TargetPath),
		        File->Size,
		        File->Sha256,
		        FOnArtifactEngineResult::CreateLambda(
		            [State](const FArtifactResult& Result)
		            {
			            if (const FArtifactError* const ResultError = Result.TryGetError())
			            {
				            State->Error.Emplace(*ResultError);
			            }
			            State->bDone = true;
		            }
		        )
		    );
	    },
	    [State]()
	    {
		    return State->bDone;
	    },
	    [this, State, Name]()
	    {
		    CheckError(Test, Name + TEXT(": the target has the file's size and sha256"), State->Error, EArtifactOutcome::Ok);
	    },
	    StepTimeoutSeconds
	);
}

void FGetTestRun::CheckNoCallbackSince(const TSharedRef<FGetCall>& Call, const TSharedRef<int32>& Callbacks, const double PauseSeconds)
{
	Pause(
	    PauseSeconds,
	    [this, Call, Callbacks]()
	    {
		    Test.TestEqual(*(Call->Name + TEXT(": no callback after it was stopped")), Call->Callbacks(), *Callbacks);
		    Test.TestEqual(*(Call->Name + TEXT(": no OnComplete")), Call->Completes, 0);
		    if (Call->Handle.IsValid())
		    {
			    Test.TestTrue(*(Call->Name + TEXT(": the handle is done")), Call->Handle->IsDone());
		    }
	    }
	);
}

FArtifactGetRequest FGetTestRun::MakeGet(const FString& ItemId, const FString& Version, const FString& TargetPath) const
{
	FArtifactGetRequest Request;
	Request.ItemId = ItemId;
	Request.Version = Version;
	Request.TargetPath = TargetOr(TargetPath);
	Request.PluginName = TestPluginName;
	return Request;
}

bool FGetTestRun::BeginGet(const TSharedRef<FGetCall>& Call, const FArtifactGetRequest& InRequest)
{
	if (!Subsystem.IsValid())
	{
		Fail(Call->Name + TEXT(": no subsystem."));
		return false;
	}

	// Bound to the call: it lives as long as a test holds it.
	FArtifactGetRequest Request = InRequest;
	FGetCall* const RawCall = &Call.Get();
	const TWeakPtr<FGetTestRun> WeakRun = SharedThis(this);
	Request.OnProgress = FOnArtifactProgress::CreateSPLambda(
	    Call,
	    [RawCall](const FArtifactProgress& Progress)
	    {
		    RawCall->Progress.Add(Progress);
		    RawCall->ProgressTimes.Add(FPlatformTime::Seconds());
		    if (RawCall->OnProgressHook)
		    {
			    RawCall->OnProgressHook(*RawCall, Progress);
		    }
	    }
	);
	Request.OnComplete = FOnArtifactGetComplete::CreateSPLambda(
	    Call,
	    [RawCall, WeakRun](const FArtifactOutcome& Outcome)
	    {
		    RawCall->Outcome.Emplace(Outcome);
		    RawCall->CompletedAt = FPlatformTime::Seconds();
		    ++RawCall->Completes;
		    if (const TSharedPtr<FGetTestRun> Pinned = WeakRun.Pin())
		    {
			    Pinned->OutcomesSeen.Add(Outcome.Code);
			    Pinned->CheckNoSecret(RawCall->Name, Outcome.Message, Outcome.Detail);
		    }
	    }
	);

	Call->StartedAt = FPlatformTime::Seconds();
	const bool bAccepted = Subsystem->GetItem(Request, Call->Handle);
	Test.TestEqual(*(Call->Name + TEXT(": no callback inside GetItem")), Call->Callbacks(), 0);
	if (!bAccepted || !Call->Handle.IsValid())
	{
		Fail(Call->Name + TEXT(": GetItem refused the request."));
		return false;
	}
	Test.TestFalse(*(Call->Name + TEXT(": the handle is not done after GetItem")), Call->Handle->IsDone());
	Test.TestTrue(*(Call->Name + TEXT(": the handle has a request id")), Call->Handle->GetRequestId().IsValid());
	return true;
}

bool FGetTestRun::BeginQuery(const TSharedRef<FQueryCall>& Call, const FString& ItemId, const FString& TargetPath)
{
	if (!Subsystem.IsValid())
	{
		Fail(Call->Name + TEXT(": no subsystem."));
		return false;
	}

	FArtifactQueryRequest Request;
	Request.ItemId = ItemId;
	Request.TargetPath = TargetOr(TargetPath);
	FQueryCall* const RawCall = &Call.Get();
	const TWeakPtr<FGetTestRun> WeakRun = SharedThis(this);
	Request.OnComplete = FOnArtifactQueryComplete::CreateSPLambda(
	    Call,
	    [RawCall, WeakRun](const FArtifactQueryResult& Result)
	    {
		    RawCall->Result.Emplace(Result);
		    RawCall->CompletedAt = FPlatformTime::Seconds();
		    ++RawCall->Completes;
		    if (const TSharedPtr<FGetTestRun> Pinned = WeakRun.Pin())
		    {
			    Pinned->CheckNoSecret(RawCall->Name, Result.Message, FString());
		    }
	    }
	);

	Call->StartedAt = FPlatformTime::Seconds();
	const bool bAccepted = Subsystem->QueryItem(Request, Call->Handle);
	Test.TestEqual(*(Call->Name + TEXT(": no callback inside QueryItem")), Call->Completes, 0);
	if (!bAccepted || !Call->Handle.IsValid())
	{
		Fail(Call->Name + TEXT(": QueryItem refused the request."));
		return false;
	}
	return true;
}

FString FGetTestRun::RequestStatuses(const TCHAR* Call)
{
	FString Statuses;
	for (const FArtifactMockRequest& Request : Requests(Call))
	{
		Statuses += (Statuses.IsEmpty() ? TEXT("") : TEXT(" ")) + FString::FromInt(Request.Status);
	}
	return Statuses;
}

void FGetTestRun::ExpectRequests(const FString& Name, const TCHAR* Call, const FString& Expected)
{
	Test.TestEqual(
	    *FString::Printf(TEXT("%s: statuses of the %s requests the mock saw"), *Name, Call != nullptr ? Call : TEXT("service and storage")),
	    RequestStatuses(Call),
	    Expected
	);
}

void FGetTestRun::ExpectToken(const FString& Name, const bool bExpected)
{
	int32 ServiceRequests = 0;
	for (const FArtifactMockRequest& Request : Requests())
	{
		if (Request.Call != TEXT("storage"))
		{
			++ServiceRequests;
			Test.TestEqual(*FString::Printf(TEXT("%s: the %s request had a bearer token"), *Name, *Request.Call), Request.bToken, bExpected);
		}
	}
	Test.TestTrue(*(Name + TEXT(": the mock saw a service request")), ServiceRequests > 0);
}

FString FGetTestRun::PartPath(const FString& ItemId, const FString& Version, const FString& TargetPath)
{
	const FArtifactFileInfo* const File = Files.Find(GetTestRunPrivate::FileKey(ItemId, Version));
	if (File == nullptr)
	{
		Fail(FString::Printf(TEXT("%s %s was not learned before its part was asked for."), *ItemId, *Version));
		return FString();
	}
	return FArtifactLocalStore::PartPath(TargetOr(TargetPath), File->Sha256);
}

int64 FGetTestRun::PartSize(const FString& ItemId, const FString& Version, const FString& TargetPath)
{
	const FString Part = PartPath(ItemId, Version, TargetPath);
	return Part.IsEmpty() ? -1 : IFileManager::Get().FileSize(*Part);
}

bool FGetTestRun::HasAnyPart(const FString& TargetPath) const
{
	// Counts empty parts too.
	const FString& Target = TargetOr(TargetPath);
	const FString Prefix = FPaths::GetCleanFilename(Target) + TEXT(".");
	const FString Ending = TEXT(".part");
	TArray<FString> Found;
	IFileManager::Get().FindFiles(Found, *(Target + TEXT(".*") + Ending), true, false);
	for (const FString& Name : Found)
	{
		// <target>.<8 lowercase hex>.part
		if (!Name.StartsWith(Prefix, ESearchCase::CaseSensitive) || Name.Len() != Prefix.Len() + PartHashLength + Ending.Len())
		{
			continue;
		}
		bool bHex = true;
		for (const TCHAR Char : Name.Mid(Prefix.Len(), PartHashLength))
		{
			bHex &= (Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'));
		}
		if (bHex)
		{
			return true;
		}
	}
	return false;
}

void FGetTestRun::CheckRecord(const FString& Name, const FString& ItemId, const FString& Version, const int64 Size, const FString& TargetPath)
{
	const FString& Target = TargetOr(TargetPath);
	const TOptional<FArtifactRecord> Record = FArtifactLocalStore::ReadTrustedRecord(ItemId, Target);
	if (!Test.TestTrue(*(Name + TEXT(": a record for the item is next to the target")), Record.IsSet()))
	{
		return;
	}
	Test.TestEqual(*(Name + TEXT(": the record's version")), Record->Version, Version);
	Test.TestEqual(*(Name + TEXT(": the record's size")), Record->Size, Size);
	Test.TestEqual(*(Name + TEXT(": the record's plugin")), Record->PluginName, FString(TestPluginName));
	Test.TestEqual(*(Name + TEXT(": the target's size")), IFileManager::Get().FileSize(*Target), Size);
}

TOptional<FString> FGetTestRun::LocalVersion(const FString& ItemId, const FString& TargetPath)
{
	FArtifactLocalResult Result;
	if (!Subsystem.IsValid() || !Subsystem->GetLocalVersion(ItemId, TargetOr(TargetPath), Result))
	{
		Test.AddError(TEXT("GetLocalVersion refused a good request."));
		return TOptional<FString>();
	}
	return Result.LocalVersion;
}

FDiskState FGetTestRun::ReadDisk(const FString& TargetPath) const
{
	const FString& Target = TargetOr(TargetPath);
	FDiskState State;
	// A test may hold the target open for writing. Without AllowWrite the read fails then.
	State.bTarget = FFileHelper::LoadFileToArray(State.Target, *Target, FILEREAD_Silent | FILEREAD_AllowWrite);

	FString RecordText;
	State.bRecord = FFileHelper::LoadFileToString(RecordText, *FArtifactLocalStore::RecordPath(Target), FFileHelper::EHashOptions::None, FILEREAD_Silent);
	const TSharedPtr<FJsonObject> Record = State.bRecord ? ParseJsonObject(RecordText) : nullptr;
	if (Record.IsValid())
	{
		// Not writtenAt: a record put back after a failed swap has a new time.
		// A missing field stays empty and shows in the compare.
		(void)Record->TryGetStringField(TEXT("item"), State.RecordItem);
		(void)Record->TryGetStringField(TEXT("version"), State.RecordVersion);
		(void)Record->TryGetStringField(TEXT("sha256"), State.RecordSha256);
		(void)Record->TryGetNumberField(TEXT("size"), State.RecordSize);
	}
	return State;
}

int32 FGetTestRun::CountFiles() const
{
	TArray<FString> Found;
	IFileManager::Get().FindFilesRecursive(Found, *Folder.Folder, TEXT("*"), true, false);
	return Found.Num();
}

const FString& FGetTestRun::TargetOr(const FString& TargetPath) const
{
	return TargetPath.IsEmpty() ? Folder.Target : TargetPath;
}

void FGetTestRun::CheckNoSecret(const FString& Name, const FText& Message, const FString& Detail)
{
	// Not the text itself: it would put the secret in the report.
	Test.TestFalse(*(Name + TEXT(": no token or link in Message")), GetTestRunPrivate::LooksSecret(Message.ToString()));
	Test.TestFalse(*(Name + TEXT(": no token or link in Detail")), GetTestRunPrivate::LooksSecret(Detail));
}
} // namespace UE::ArtifactDownloader::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
