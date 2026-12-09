// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactDownloaderSubsystem.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Features/IModularFeatures.h"
#include "IEditorAccount.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "OnlineSubsystem.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "ArtifactAgreementSweep.h"
#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderJob.h"
#include "ArtifactDownloaderLog.h"
#include "ArtifactDownloaderSettings.h"
#include "ArtifactLocalStore.h"
#include "ArtifactService.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ArtifactDownloaderSubsystem)

namespace UE::ArtifactDownloader::Private
{
FString RequestIdForLog(const FGuid& RequestId)
{
	return RequestId.ToString(EGuidFormats::DigitsWithHyphensLower);
}

FString OutcomeNameForLog(const EArtifactOutcome Code)
{
	return StaticEnum<EArtifactOutcome>()->GetNameStringByValue(static_cast<int64>(Code));
}

/** The checks every call shares. Logs the field that is wrong. */
bool CheckItemAndPath(const TCHAR* Call, const FString& ItemId, const FString& TargetPath)
{
	if (ItemId.IsEmpty())
	{
		UE_LOGF(LogArtifactDownloader, Error, "%ls refused: ItemId is empty.", Call);
		return false;
	}
	if (TargetPath.IsEmpty())
	{
		UE_LOGF(LogArtifactDownloader, Error, "%ls refused: TargetPath is empty.", Call);
		return false;
	}
	// "C:foo" is relative to the drive's current folder.
	const bool bHasDrive = TargetPath.Len() >= 2 && FChar::IsAlpha(TargetPath[0]) && TargetPath[1] == TEXT(':');
	const bool bDriveRelative = bHasDrive && (TargetPath.Len() < 3 || (TargetPath[2] != TEXT('/') && TargetPath[2] != TEXT('\\')));
	if (bDriveRelative || FPaths::IsRelative(TargetPath))
	{
		UE_LOGF(LogArtifactDownloader, Error, "%ls refused: TargetPath '%ls' is not an absolute path.", Call, *TargetPath);
		return false;
	}
	return true;
}

/** The registered host account, or null. Game thread. */
IEditorAccount* FindEditorAccount()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	return ModularFeatures.IsModularFeatureAvailable(IEditorAccount::GetModularFeatureName())
	         ? &ModularFeatures.GetModularFeature<IEditorAccount>(IEditorAccount::GetModularFeatureName())
	         : nullptr;
}

/** User 0's token from the online subsystem, or empty when not signed in. */
FString TokenFromOnlineSubsystem()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("OnlineSubsystem")))
	{
		return FString();
	}

	const IOnlineSubsystem* const OnlineSubsystem = IOnlineSubsystem::Get();
	const IOnlineIdentityPtr Identity = OnlineSubsystem ? OnlineSubsystem->GetIdentityInterface() : nullptr;
	return Identity.IsValid() ? Identity->GetAuthToken(0) : FString();
}

/** The service URL from the settings. False, with the settings' own Error line, when there is none. */
bool ServiceUrlFromSettings(FString& OutUrl)
{
	return GetDefault<UArtifactDownloaderSettings>()->GetServiceUrl(OutUrl);
}

/** One Query. Game thread only. OnDone fires once, never after Cancel. */
class FArtifactQuery : public TSharedFromThis<FArtifactQuery>
{
public:
	using FOnDone = TFunction<void(const FArtifactQueryResult&)>;

	FArtifactQuery(const FArtifactQueryRequest& InRequest, const FGuid& InRequestId, IArtifactJobOwner& InOwner, FOnDone InOnDone)
	    : Request(InRequest)
	    , RequestId(InRequestId)
	    , Owner(InOwner)
	    , OnDone(MoveTemp(InOnDone))
	{
	}

	/** Runs the Query. Call once, from a tick. */
	void Start()
	{
		bStarted = true;
		ReadLocalVersion();

		// With a host account the user must be signed in. With none the Query is anonymous.
		if (!Owner.IsAnonymous() && !Owner.IsSignedIn())
		{
			Finish(MakeArtifactError(EArtifactOutcome::NotSignedIn, TEXT("Not signed in")));
			return;
		}

		FArtifactService* const Service = Owner.GetService();
		if (Service == nullptr)
		{
			Finish(MakeArtifactError(EArtifactOutcome::InternalError, TEXT("No service URL")));
			return;
		}

		Service->FetchItemInfo(Request.ItemId, FOnArtifactItemInfo::CreateSP(this, &FArtifactQuery::OnItemInfo));
	}

	/** No OnDone after this returns. */
	void Cancel()
	{
		bFinished = true;
		StopSweep();
	}

	/** Ends with Error, through OnDone. No effect once finished or cancelled. */
	void EndNow(const FArtifactError& Error)
	{
		if (!bFinished)
		{
			if (!bStarted)
			{
				// Ended before it ran: the result still says what is on disk.
				ReadLocalVersion();
			}
			StopSweep();
			Finish(Error);
		}
	}

	bool IsStarted() const
	{
		return bStarted;
	}

	bool IsFinished() const
	{
		return bFinished;
	}

	const FGuid& GetRequestId() const
	{
		return RequestId;
	}

	const FArtifactQueryRequest& GetRequest() const
	{
		return Request;
	}

private:
	void ReadLocalVersion()
	{
		const TOptional<FArtifactRecord> Record = FArtifactLocalStore::ReadTrustedRecord(Request.ItemId, Request.TargetPath);
		if (Record.IsSet())
		{
			Result.LocalVersion = Record->Version;
		}
	}

	void OnItemInfo(const FArtifactItemInfoResult& ItemResult)
	{
		if (bFinished)
		{
			return;
		}
		if (ItemResult.HasError())
		{
			Finish(ItemResult.GetError());
			return;
		}

		const FArtifactItemInfo& Info = ItemResult.GetValue();
		Result.LiveVersion = Info.LiveVersion;
		for (const FArtifactFileInfo& File : Info.Files)
		{
			FArtifactVersionInfo& Version = Result.Versions.AddDefaulted_GetRef();
			Version.Version = File.Version;
			Version.Size = File.Size;
			if (Info.LiveVersion.IsSet() && Result.LiveSize == 0 && File.Version == Info.LiveVersion.GetValue())
			{
				Result.LiveSize = File.Size;
			}
		}

		TArray<FString> AgreementIds;
		for (const FArtifactAgreement& Agreement : Info.Agreements)
		{
			AgreementIds.Add(Agreement.Id);
		}
		if (AgreementIds.IsEmpty())
		{
			// Nothing to check: no sweep.
			FArtifactError Ok;
			Ok.Code = EArtifactOutcome::Ok;
			Finish(Ok);
			return;
		}

		FArtifactService* const Service = Owner.GetService();
		if (Service == nullptr)
		{
			Finish(MakeArtifactError(EArtifactOutcome::InternalError, TEXT("No service URL")));
			return;
		}

		// A Query accepts nothing for the user, so the accepted list is empty.
		const TWeakPtr<FArtifactQuery> WeakThis = AsShared();
		Sweep = FArtifactAgreementSweep::Start(
		    *Service,
		    RequestId,
		    AgreementIds,
		    TArray<FArtifactAgreement>(),
		    [WeakThis](FArtifactAgreementSweepResult&& SweepResult)
		    {
			    const TSharedPtr<FArtifactQuery> This = WeakThis.Pin();
			    if (This.IsValid())
			    {
				    This->OnSweepDone(SweepResult);
			    }
		    }
		);
	}

	void OnSweepDone(const FArtifactAgreementSweepResult& SweepResult)
	{
		if (bFinished)
		{
			return;
		}
		if (SweepResult.HasError())
		{
			Finish(SweepResult.GetError());
			return;
		}

		Result.Agreements = SweepResult.GetValue().Missing;

		FArtifactError Ok;
		Ok.Code = EArtifactOutcome::Ok;
		Finish(Ok);
	}

	void StopSweep()
	{
		if (Sweep.IsValid())
		{
			Sweep->Cancel();
			Sweep.Reset();
		}
	}

	void Finish(const FArtifactError& Error)
	{
		bFinished = true;
		Sweep.Reset();

		Result.Code = Error.Code;
		Result.Message = MakeOutcomeMessage(Error.Code, Error.ServiceMessage, Owner.IsHostSignedIn());
		if (Error.Code != EArtifactOutcome::Ok)
		{
			// A failed Query says only what is on disk.
			Result.LiveVersion.Reset();
			Result.LiveSize = 0;
			Result.Versions.Reset();
			Result.Agreements.Reset();
		}

		const FString Id = RequestIdForLog(RequestId);
		const FString Outcome = OutcomeNameForLog(Error.Code);
		if (Error.Code == EArtifactOutcome::Ok)
		{
			UE_LOGF(
			    LogArtifactDownloader,
			    Log,
			    "Request %ls: Query outcome %ls: live '%ls', %d versions, %d agreements to accept, local '%ls'.",
			    *Id,
			    *Outcome,
			    Result.LiveVersion.IsSet() ? *Result.LiveVersion.GetValue() : TEXT(""),
			    Result.Versions.Num(),
			    Result.Agreements.Num(),
			    Result.LocalVersion.IsSet() ? *Result.LocalVersion.GetValue() : TEXT("")
			);
		}
		else
		{
			UE_LOGF(LogArtifactDownloader, Warning, "Request %ls: Query outcome %ls: %ls.", *Id, *Outcome, *Error.Detail);
		}

		// The owner may drop this Query inside OnDone.
		const TSharedRef<FArtifactQuery> KeepAlive = AsShared();
		OnDone(Result);
	}

	FArtifactQueryRequest Request;
	FGuid RequestId;
	IArtifactJobOwner& Owner;
	FOnDone OnDone;
	FArtifactQueryResult Result;
	TSharedPtr<FArtifactAgreementSweep> Sweep;
	bool bStarted = false;
	bool bFinished = false;
};
} // namespace UE::ArtifactDownloader::Private

struct UArtifactDownloaderSubsystem::FImpl
    : public IArtifactJobOwner
    , public TSharedFromThis<UArtifactDownloaderSubsystem::FImpl>
{
	using FArtifactQuery = UE::ArtifactDownloader::Private::FArtifactQuery;

	/** One Get in the queue. */
	struct FGetEntry
	{
		TSharedRef<FArtifactDownloaderJob> Job;
		TWeakPtr<FArtifactRequestHandle> Handle;
		bool bStarted = false;
		bool bQueuedReported = false;
	};

	/** One Query. */
	struct FQueryEntry
	{
		TSharedRef<FArtifactQuery> Query;
		TWeakPtr<FArtifactRequestHandle> Handle;

		/** The booked start. Not valid once it ran. */
		FTSTicker::FDelegateHandle StartHandle;
	};

	using FAccountFinder = TFunction<IEditorAccount*()>;
	using FUrlSource = TFunction<bool(FString& OutUrl)>;

	/** Where the host account, the service URL and the token come from. Tests pass their own. */
	FImpl(FAccountFinder InAccountFinder, FUrlSource InUrlSource, FArtifactTokenGetter InTokenGetter)
	    : AccountFinder(MoveTemp(InAccountFinder))
	    , UrlSource(MoveTemp(InUrlSource))
	    , TokenGetter(MoveTemp(InTokenGetter))
	{
	}

	virtual ~FImpl() override
	{
		Shutdown();
	}

	// IArtifactJobOwner

	virtual bool IsAnonymous() const override
	{
		// The client in use decides. It may still be the signed-in one after the host has gone.
		return Service.IsValid() ? Service->IsAnonymous() : !HasHost();
	}

	virtual bool IsSignedIn() const override
	{
		if (!IsHostSignedIn())
		{
			return false;
		}
		// No service: ask the getter.
		return Service.IsValid() ? Service->HasToken() : (TokenGetter && !TokenGetter().IsEmpty());
	}

	virtual bool IsHostSignedIn() const override
	{
		return WatchedAccount != nullptr && WatchedAccount->IsSignedIn();
	}

	virtual FArtifactService* GetService() override
	{
		return Service.Get();
	}

	// Requests

	void AddGet(const FArtifactGetRequest& Request, const FGuid& RequestId, const TSharedRef<FArtifactRequestHandle>& Handle)
	{
		const TWeakPtr<FImpl> WeakThis = AsShared();
		const TSharedRef<FArtifactDownloaderJob> Job = MakeShared<FArtifactDownloaderJob>(
		    Request,
		    RequestId,
		    *this,
		    [WeakThis, RequestId](const FArtifactOutcome& Outcome)
		    {
			    const TSharedPtr<FImpl> This = WeakThis.Pin();
			    if (This.IsValid())
			    {
				    This->OnGetDone(RequestId, Outcome);
			    }
		    }
		);
		Gets.Add(FGetEntry{ Job, Handle });
		BookStartNextGet();
	}

	void AddQuery(const FArtifactQueryRequest& Request, const FGuid& RequestId, const TSharedRef<FArtifactRequestHandle>& Handle)
	{
		const TWeakPtr<FImpl> WeakThis = AsShared();
		const TSharedRef<FArtifactQuery> Query = MakeShared<FArtifactQuery>(
		    Request,
		    RequestId,
		    *this,
		    [WeakThis, RequestId](const FArtifactQueryResult& Result)
		    {
			    const TSharedPtr<FImpl> This = WeakThis.Pin();
			    if (This.IsValid())
			    {
				    This->OnQueryDone(RequestId, Result);
			    }
		    }
		);
		// Queries do not wait behind Gets: each starts on the next tick, never in here.
		const FTSTicker::FDelegateHandle StartHandle = FTSTicker::GetCoreTicker().AddTicker(
		    FTickerDelegate::CreateLambda(
		        [WeakThis, RequestId](const float DeltaSeconds)
		        {
			        const TSharedPtr<FImpl> This = WeakThis.Pin();
			        if (This.IsValid())
			        {
				        This->StartQuery(RequestId);
			        }
			        return false;
		        }
		    )
		);
		Queries.Add(FQueryEntry{ Query, Handle, StartHandle });
	}

	void Cancel(const FGuid& RequestId)
	{
		const int32 GetIndex = Gets.IndexOfByPredicate(
		    [&RequestId](const FGetEntry& Entry)
		    {
			    return Entry.Job->GetRequestId() == RequestId;
		    }
		);
		if (GetIndex != INDEX_NONE)
		{
			const FGetEntry Entry = Gets[GetIndex];
			Gets.RemoveAt(GetIndex);
			MarkDone(Entry.Handle);
			Entry.Job->Cancel();
			UE_LOGF(LogArtifactDownloader, Log, "Request %ls: Get cancelled by the caller.", *UE::ArtifactDownloader::Private::RequestIdForLog(RequestId));
			BookStartNextGet();
			return;
		}

		const int32 QueryIndex = Queries.IndexOfByPredicate(
		    [&RequestId](const FQueryEntry& Entry)
		    {
			    return Entry.Query->GetRequestId() == RequestId;
		    }
		);
		if (QueryIndex != INDEX_NONE)
		{
			const FQueryEntry Entry = Queries[QueryIndex];
			Queries.RemoveAt(QueryIndex);
			RemoveStartTicker(Entry);
			MarkDone(Entry.Handle);
			Entry.Query->Cancel();
			UE_LOGF(LogArtifactDownloader, Log, "Request %ls: Query cancelled by the caller.", *UE::ArtifactDownloader::Private::RequestIdForLog(RequestId));
		}
	}

	/** Editor close. Cancels everything and waits for the hash worker. No callback fires. */
	void Shutdown()
	{
		if (bShutDown)
		{
			return;
		}
		bShutDown = true;

		if (StartNextGetHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(StartNextGetHandle);
			StartNextGetHandle.Reset();
		}

		const TArray<FGetEntry> GetsNow = MoveTemp(Gets);
		Gets.Reset();
		for (const FGetEntry& Entry : GetsNow)
		{
			Entry.Job->Shutdown();
			MarkDone(Entry.Handle);
		}

		const TArray<FQueryEntry> QueriesNow = MoveTemp(Queries);
		Queries.Reset();
		for (const FQueryEntry& Entry : QueriesNow)
		{
			RemoveStartTicker(Entry);
			Entry.Query->Cancel();
			MarkDone(Entry.Handle);
		}

		Service.Reset();
		StopWatchingAccount();
	}

private:
	friend struct UE::ArtifactDownloader::FSubsystemTestHook;

	bool HasHost() const
	{
		return WatchedAccount != nullptr;
	}

	static void MarkDone(const TWeakPtr<FArtifactRequestHandle>& WeakHandle)
	{
		const TSharedPtr<FArtifactRequestHandle> Handle = WeakHandle.Pin();
		if (Handle.IsValid())
		{
			Handle->bDone = true;
		}
	}

	static void RemoveStartTicker(const FQueryEntry& Entry)
	{
		if (Entry.StartHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Entry.StartHandle);
		}
	}

	/** Finds the host account and makes the service client. Before a Get or Query runs. */
	void PrepareToSend()
	{
		UpdateAccount();
		UpdateService();
	}

	// Queries

	/** Runs one Query, on the tick after QueryItem. Callbacks may fire in here. */
	void StartQuery(const FGuid& RequestId)
	{
		// A callback fired by the Query may drop the subsystem.
		const TSharedRef<FImpl> KeepAlive = AsShared();
		if (bShutDown)
		{
			return;
		}

		const int32 Index = Queries.IndexOfByPredicate(
		    [&RequestId](const FQueryEntry& Entry)
		    {
			    return Entry.Query->GetRequestId() == RequestId;
		    }
		);
		if (Index == INDEX_NONE)
		{
			return;
		}
		// The ticker runs once and removes itself.
		Queries[Index].StartHandle.Reset();

		// Start may end the Query and change the list, so hold the Query itself.
		const TSharedRef<FArtifactQuery> Query = Queries[Index].Query;
		if (!Query->IsStarted() && !Query->IsFinished())
		{
			PrepareToSend();
			Query->Start();
		}
	}

	// Queue

	void BookStartNextGet()
	{
		if (bStartNextGetBooked || bShutDown)
		{
			return;
		}
		bStartNextGetBooked = true;
		StartNextGetHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FImpl::OnStartNextGetTick));
	}

	bool OnStartNextGetTick(const float DeltaSeconds)
	{
		// A callback fired in here may drop the subsystem.
		const TSharedRef<FImpl> KeepAlive = AsShared();
		bStartNextGetBooked = false;
		StartNextGetHandle.Reset();
		StartNextGet();
		return false;
	}

	/** Only the first Get ever runs. */
	bool IsGetRunning() const
	{
		return !Gets.IsEmpty() && Gets[0].bStarted;
	}

	bool HasActiveRequest() const
	{
		return IsGetRunning()
		    || Queries.ContainsByPredicate(
		        [](const FQueryEntry& Entry)
		        {
			        return Entry.Query->IsStarted();
		        }
		    );
	}

	/** Tells waiting Gets they are queued, then starts the first Get when none runs. May fire callbacks. */
	void StartNextGet()
	{
		if (bShutDown)
		{
			return;
		}
		for (int32 Index = 1; Index < Gets.Num(); ++Index)
		{
			check(!Gets[Index].bStarted);
		}

		// Tell each Get that has to wait, once.
		TArray<TSharedRef<FArtifactDownloaderJob>> Waiting;
		for (int32 Index = 1; Index < Gets.Num(); ++Index)
		{
			FGetEntry& Entry = Gets[Index];
			if (!Entry.bQueuedReported)
			{
				Entry.bQueuedReported = true;
				Waiting.Add(Entry.Job);
			}
		}
		for (const TSharedRef<FArtifactDownloaderJob>& Job : Waiting)
		{
			if (bShutDown)
			{
				return;
			}
			if (!Job->IsFinished())
			{
				Job->ReportQueued();
			}
		}

		if (bShutDown || Gets.IsEmpty() || IsGetRunning())
		{
			return;
		}
		PrepareToSend();
		Gets[0].bStarted = true;
		// Start may end the Get and change the queue, so hold the job itself.
		const TSharedRef<FArtifactDownloaderJob> Job = Gets[0].Job;
		Job->Start();
	}

	void OnGetDone(const FGuid& RequestId, const FArtifactOutcome& Outcome)
	{
		// The host may report a change inside StartSignIn, and a listener may cancel this Get or shut down.
		// So ask first, while the Get is still listed, and look it up after.
		if (Outcome.Code == EArtifactOutcome::NotSignedIn)
		{
			AskHostToSignIn();
		}
		if (bShutDown)
		{
			return;
		}

		const int32 Index = Gets.IndexOfByPredicate(
		    [&RequestId](const FGetEntry& Entry)
		    {
			    return Entry.Job->GetRequestId() == RequestId;
		    }
		);
		if (Index == INDEX_NONE)
		{
			return;
		}
		const FGetEntry Entry = Gets[Index];
		Gets.RemoveAt(Index);

		// Done before OnComplete, so a Cancel inside it does nothing.
		MarkDone(Entry.Handle);
		Entry.Job->GetRequest().OnComplete.ExecuteIfBound(Outcome);
		BookStartNextGet();
	}

	void OnQueryDone(const FGuid& RequestId, const FArtifactQueryResult& Result)
	{
		// As in OnGetDone: ask first, then see if the Query is still listed.
		if (Result.Code == EArtifactOutcome::NotSignedIn)
		{
			AskHostToSignIn();
		}
		if (bShutDown)
		{
			return;
		}

		const int32 Index = Queries.IndexOfByPredicate(
		    [&RequestId](const FQueryEntry& Entry)
		    {
			    return Entry.Query->GetRequestId() == RequestId;
		    }
		);
		if (Index == INDEX_NONE)
		{
			return;
		}
		const FQueryEntry Entry = Queries[Index];
		Queries.RemoveAt(Index);

		// Ended before it ran: the booked start has nothing left to do.
		RemoveStartTicker(Entry);
		MarkDone(Entry.Handle);
		Entry.Query->GetRequest().OnComplete.ExecuteIfBound(Result);
	}

	// Service

	/** Makes the service client for the URL, anonymous with no host account. Both are read again only when nothing is in flight. */
	void UpdateService()
	{
		if (HasActiveRequest())
		{
			return;
		}

		FString Url;
		if (!UrlSource || !UrlSource(Url))
		{
			// The source logged why.
			Service.Reset();
			ServiceUrl.Reset();
			return;
		}
		const bool bNoHost = !HasHost();
		// Rebuild when the host appeared or went away.
		const bool bHostChanged = Service.IsValid() && Service->IsAnonymous() != bNoHost;
		if (!Service.IsValid() || Url != ServiceUrl || bHostChanged)
		{
			ServiceUrl = Url;
			Service = MakeUnique<FArtifactService>(Url, TokenGetter, bNoHost);
		}
	}

	// Account

	/** Finds the host account. It may register after this subsystem starts, so this runs at each request. */
	void UpdateAccount()
	{
		IEditorAccount* const Account = AccountFinder ? AccountFinder() : nullptr;
		if (Account == WatchedAccount)
		{
			return;
		}
		// The host appeared or went away: switch once nothing runs.
		const bool bHostChanged = (Account == nullptr) != IsAnonymous();
		if (bHostChanged && HasActiveRequest())
		{
			return;
		}
		StopWatchingAccount();
		if (Account != nullptr)
		{
			WatchAccount(*Account);
		}
	}

	void WatchAccount(IEditorAccount& Account)
	{
		WatchedAccount = &Account;
		bLastSignedIn = Account.IsSignedIn();
		bSignInAsked = false;
		AccountChangedHandle = Account.OnAccountChanged().AddSP(this, &FImpl::OnAccountChanged);

		// The host can unregister before the editor closes, and its delegate goes with it.
		FeatureUnregisteredHandle = IModularFeatures::Get().OnModularFeatureUnregistered().AddSP(this, &FImpl::OnFeatureUnregistered);
	}

	void StopWatchingAccount()
	{
		if (WatchedAccount != nullptr)
		{
			WatchedAccount->OnAccountChanged().Remove(AccountChangedHandle);
			WatchedAccount = nullptr;
		}
		AccountChangedHandle.Reset();

		if (FeatureUnregisteredHandle.IsValid())
		{
			IModularFeatures::Get().OnModularFeatureUnregistered().Remove(FeatureUnregisteredHandle);
			FeatureUnregisteredHandle.Reset();
		}
		bLastSignedIn = false;
		bSignInAsked = false;
	}

	void OnFeatureUnregistered(const FName& Type, IModularFeature* const ModularFeature)
	{
		if (Type == IEditorAccount::GetModularFeatureName() && ModularFeature == WatchedAccount)
		{
			StopWatchingAccount();
		}
	}

	void OnAccountChanged()
	{
		if (WatchedAccount == nullptr || bShutDown)
		{
			return;
		}
		// A callback fired by the sign-out may drop the subsystem.
		const TSharedRef<FImpl> KeepAlive = AsShared();

		bSignInAsked = false;
		const bool bSignedInNow = WatchedAccount->IsSignedIn();
		const bool bSignedOut = bLastSignedIn && !bSignedInNow;
		bLastSignedIn = bSignedInNow;
		if (bSignedOut)
		{
			EndAllAsSignedOut();
		}
	}

	/** The user signed out: every Get and Query ends NotSignedIn, one callback each. */
	void EndAllAsSignedOut()
	{
		UE_LOGF(LogArtifactDownloader, Log, "The host signed out. Ending %d Gets and %d Queries.", Gets.Num(), Queries.Num());

		// No sign-in window right after a sign-out.
		const TGuardValue<bool> InSignOut(bInSignOut, true);

		// Callbacks may add requests. Those are not ended by this sign-out.
		const TArray<FGetEntry> GetsNow = Gets;
		const TArray<FQueryEntry> QueriesNow = Queries;

		if (Service.IsValid())
		{
			Service->HandleSignOut();
		}

		const FArtifactError Error = UE::ArtifactDownloader::MakeArtifactError(EArtifactOutcome::NotSignedIn, TEXT("Signed out"));
		for (const FGetEntry& Entry : GetsNow)
		{
			if (!Entry.Job->IsFinished())
			{
				Entry.Job->EndNow(Error);
			}
		}
		for (const FQueryEntry& Entry : QueriesNow)
		{
			Entry.Query->EndNow(Error);
		}
	}

	/** Asks the host to open its sign-in, at most once until the account changes. */
	void AskHostToSignIn()
	{
		if (bInSignOut || bShutDown || bSignInAsked || WatchedAccount == nullptr || !WatchedAccount->CanSignIn())
		{
			return;
		}
		// Set first: the host may report a change before StartSignIn returns.
		bSignInAsked = true;
		UE_LOGF(LogArtifactDownloader, Log, "Not signed in. Asking the host to sign in.");
		if (!WatchedAccount->StartSignIn())
		{
			// No sign-in started, so the next NotSignedIn may ask again.
			bSignInAsked = false;
		}
	}

	TArray<FGetEntry> Gets;
	TArray<FQueryEntry> Queries;

	/** The registered host account, or null. */
	FAccountFinder AccountFinder;

	/** The service URL. False when there is none. */
	FUrlSource UrlSource;

	/** The one place the token is read. Empty means not signed in. Not called with no host account. */
	FArtifactTokenGetter TokenGetter;

	/** Anonymous when it was made with no host account. Made again when that changes and nothing is in flight. */
	TUniquePtr<FArtifactService> Service;

	/** The URL Service was made with. */
	FString ServiceUrl;

	/** The host account, or null when there is none. Not owned. */
	IEditorAccount* WatchedAccount = nullptr;
	FDelegateHandle AccountChangedHandle;
	FDelegateHandle FeatureUnregisteredHandle;
	FTSTicker::FDelegateHandle StartNextGetHandle;

	bool bStartNextGetBooked = false;
	bool bShutDown = false;

	/** StartSignIn was called and the account has not changed since. */
	bool bSignInAsked = false;
	bool bLastSignedIn = false;
	bool bInSignOut = false;
};

FArtifactRequestHandle::FArtifactRequestHandle(UArtifactDownloaderSubsystem* InOwner, const FGuid& InRequestId)
    : Owner(InOwner)
    , RequestId(InRequestId)
{
}

void FArtifactRequestHandle::Cancel()
{
	check(IsInGameThread());

	if (bDone)
	{
		return;
	}
	bDone = true;

	UArtifactDownloaderSubsystem* const Subsystem = Owner.Get();
	if (Subsystem != nullptr)
	{
		Subsystem->CancelRequest(RequestId);
	}
}

bool FArtifactRequestHandle::IsDone() const
{
	return bDone;
}

FGuid FArtifactRequestHandle::GetRequestId() const
{
	return RequestId;
}

void UArtifactDownloaderSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Impl = MakeShared<FImpl>(
	    &UE::ArtifactDownloader::Private::FindEditorAccount,
	    &UE::ArtifactDownloader::Private::ServiceUrlFromSettings,
	    &UE::ArtifactDownloader::Private::TokenFromOnlineSubsystem
	);
}

void UArtifactDownloaderSubsystem::Deinitialize()
{
	if (Impl.IsValid())
	{
		// Shutdown may run inside one of Impl's own callbacks, which holds it until it returns.
		const TSharedPtr<FImpl> Old = MoveTemp(Impl);
		Impl.Reset();
		Old->Shutdown();
	}
	Super::Deinitialize();
}

bool UArtifactDownloaderSubsystem::GetLocalVersion(const FString& ItemId, const FString& TargetPath, FArtifactLocalResult& OutResult) const
{
	check(IsInGameThread());

	OutResult = FArtifactLocalResult();
	if (!UE::ArtifactDownloader::Private::CheckItemAndPath(TEXT("GetLocalVersion"), ItemId, TargetPath))
	{
		return false;
	}

	const TOptional<FArtifactRecord> Record = FArtifactLocalStore::ReadTrustedRecord(ItemId, TargetPath);
	if (Record.IsSet())
	{
		OutResult.LocalVersion = Record->Version;
		OutResult.LocalSize = Record->Size;
	}
	return true;
}

bool UArtifactDownloaderSubsystem::QueryItem(const FArtifactQueryRequest& Request, TSharedPtr<FArtifactRequestHandle>& OutHandle)
{
	check(IsInGameThread());

	OutHandle.Reset();
	if (!UE::ArtifactDownloader::Private::CheckItemAndPath(TEXT("QueryItem"), Request.ItemId, Request.TargetPath))
	{
		return false;
	}
	if (!Request.OnComplete.IsBound())
	{
		UE_LOGF(LogArtifactDownloader, Error, "QueryItem refused: OnComplete is not bound.");
		return false;
	}
	if (!Impl.IsValid())
	{
		UE_LOGF(LogArtifactDownloader, Error, "QueryItem refused: the subsystem is shut down.");
		return false;
	}

	const FGuid RequestId = FGuid::NewGuid();
	const TSharedRef<FArtifactRequestHandle> Handle = MakeShareable(new FArtifactRequestHandle(this, RequestId));
	UE_LOGF(
	    LogArtifactDownloader,
	    Log,
	    "Request %ls: Query accepted: item '%ls', path '%ls'.",
	    *UE::ArtifactDownloader::Private::RequestIdForLog(RequestId),
	    *Request.ItemId,
	    *Request.TargetPath
	);

	// Nothing fires in here: the Query starts on a later tick.
	Impl->AddQuery(Request, RequestId, Handle);
	OutHandle = Handle;
	return true;
}

bool UArtifactDownloaderSubsystem::GetItem(const FArtifactGetRequest& Request, TSharedPtr<FArtifactRequestHandle>& OutHandle)
{
	check(IsInGameThread());

	OutHandle.Reset();
	if (!UE::ArtifactDownloader::Private::CheckItemAndPath(TEXT("GetItem"), Request.ItemId, Request.TargetPath))
	{
		return false;
	}
	if (Request.Version.IsEmpty())
	{
		UE_LOGF(LogArtifactDownloader, Error, "GetItem refused: Version is empty.");
		return false;
	}
	if (Request.PluginName.IsEmpty())
	{
		UE_LOGF(LogArtifactDownloader, Error, "GetItem refused: PluginName is empty.");
		return false;
	}
	for (int32 Index = 0; Index < Request.AcceptedAgreements.Num(); ++Index)
	{
		if (Request.AcceptedAgreements[Index].Id.IsEmpty())
		{
			UE_LOGF(LogArtifactDownloader, Error, "GetItem refused: AcceptedAgreements[%d] has an empty Id.", Index);
			return false;
		}
	}
	if (!Request.OnComplete.IsBound())
	{
		UE_LOGF(LogArtifactDownloader, Error, "GetItem refused: OnComplete is not bound.");
		return false;
	}
	if (!Impl.IsValid())
	{
		UE_LOGF(LogArtifactDownloader, Error, "GetItem refused: the subsystem is shut down.");
		return false;
	}

	const FGuid RequestId = FGuid::NewGuid();
	const TSharedRef<FArtifactRequestHandle> Handle = MakeShareable(new FArtifactRequestHandle(this, RequestId));
	UE_LOGF(
	    LogArtifactDownloader,
	    Log,
	    "Request %ls: Get accepted: item '%ls', version '%ls', path '%ls', plugin '%ls'.",
	    *UE::ArtifactDownloader::Private::RequestIdForLog(RequestId),
	    *Request.ItemId,
	    *Request.Version,
	    *Request.TargetPath,
	    *Request.PluginName
	);

	// Nothing fires in here: the Get starts on a later tick.
	Impl->AddGet(Request, RequestId, Handle);
	OutHandle = Handle;
	return true;
}

void UArtifactDownloaderSubsystem::CancelRequest(const FGuid& RequestId)
{
	if (Impl.IsValid())
	{
		Impl->Cancel(RequestId);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
UArtifactDownloaderSubsystem* UE::ArtifactDownloader::FSubsystemTestHook::Make(
    TFunction<IEditorAccount*()> AccountFinder, TFunction<bool(FString& OutUrl)> UrlSource, TFunction<FString()> TokenGetter
)
{
	check(IsInGameThread());

	UArtifactDownloaderSubsystem* const Subsystem = NewObject<UArtifactDownloaderSubsystem>(GetTransientPackage());
	Subsystem->Impl = MakeShared<UArtifactDownloaderSubsystem::FImpl>(MoveTemp(AccountFinder), MoveTemp(UrlSource), MoveTemp(TokenGetter));
	return Subsystem;
}

void UE::ArtifactDownloader::FSubsystemTestHook::UnregisterHost(UArtifactDownloaderSubsystem& Subsystem, IEditorAccount& Account)
{
	check(IsInGameThread());

	if (Subsystem.Impl.IsValid())
	{
		Subsystem.Impl->OnFeatureUnregistered(IEditorAccount::GetModularFeatureName(), &Account);
	}
}
#endif // WITH_DEV_AUTOMATION_TESTS
