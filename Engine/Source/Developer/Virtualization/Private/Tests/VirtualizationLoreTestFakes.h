// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "Misc/ScopeLock.h"
#include "VirtualizationLoreConnection.h"

#include <atomic>

namespace UE::Virtualization
{

/** What a fake Lore remote holds and what was asked of it. Shared by the sessions opened on it. */
class FFakeLoreRemote
{
public:
	void AddPayload(const FIoHash& Id, FSharedBuffer Data) { FScopeLock Lock(&CS); Content.Add(Id, MoveTemp(Data)); }
	/** The id exists but reading it finds nothing. */
	void AddIdWithoutContent(const FIoHash& Id) { FScopeLock Lock(&CS); Content.Add(Id, FSharedBuffer()); }
	/** Asking about the id is answered with an error for that id. */
	void AddIdError(const FIoHash& Id) { FScopeLock Lock(&CS); ErrorIds.Add(Id); }
	void SetTransportFailure(bool bFail) { FScopeLock Lock(&CS); bTransportFailure = bFail; }
	/** Calls fail the way they do when Lore says its store is overloaded. */
	void SetOverloaded(bool bFail) { FScopeLock Lock(&CS); bOverloaded = bFail; }

	int32 NumExistsCalls() const { FScopeLock Lock(&CS); return ExistsCalls; }
	int32 NumPullCalls() const { FScopeLock Lock(&CS); return PullCalls; }
	int32 NumCloseCalls() const { FScopeLock Lock(&CS); return CloseCalls; }

private:
	friend class FFakeLoreSession;

	mutable FCriticalSection CS;
	TMap<FIoHash, FSharedBuffer> Content;
	TSet<FIoHash> ErrorIds;
	bool bTransportFailure = false;
	bool bOverloaded = false;
	int32 ExistsCalls = 0;
	int32 PullCalls = 0;
	int32 CloseCalls = 0;
};

class FFakeLoreSession final : public ILoreSession
{
public:
	explicit FFakeLoreSession(TSharedRef<FFakeLoreRemote> InRemote)
		: Remote(MoveTemp(InRemote))
	{
	}

	virtual bool DoPayloadsExist(TConstArrayView<FIoHash> Ids, TArray<ELoreItemStatus>& OutStatus, FString& OutError) override
	{
		TArray<FSharedBuffer> Data;
		return Answer(Ids, OutStatus, Data, OutError, Remote->ExistsCalls, /*bRead*/ false);
	}

	virtual bool PullPayloads(TConstArrayView<FIoHash> Ids, TArray<ELoreItemStatus>& OutStatus, TArray<FSharedBuffer>& OutData,
		FString& OutError) override
	{
		return Answer(Ids, OutStatus, OutData, OutError, Remote->PullCalls, /*bRead*/ true);
	}

	virtual void Close() override
	{
		FScopeLock Lock(&Remote->CS);
		Remote->CloseCalls += bClosed ? 0 : 1;
		bClosed = true;
	}

private:
	/** As a real session: false only when the call fails as a whole; an id with an error keeps the status Error. */
	bool Answer(TConstArrayView<FIoHash> Ids, TArray<ELoreItemStatus>& OutStatus, TArray<FSharedBuffer>& OutData, FString& OutError,
		int32& Calls, bool bRead)
	{
		OutStatus.Init(ELoreItemStatus::Error, Ids.Num());
		OutData.Init(FSharedBuffer(), Ids.Num());
		FScopeLock Lock(&Remote->CS);
		if (bClosed)
		{
			OutError = TEXT("session closed");
			return false;
		}
		++Calls;
		if (Remote->bTransportFailure)
		{
			OutError = TEXT("fake transport failure");
			return false;
		}
		if (Remote->bOverloaded)
		{
			OutError = FString::Printf(TEXT("%s: fake slow down"), LoreOverloadedError);
			return false;
		}
		for (int32 Index = 0; Index < Ids.Num(); ++Index)
		{
			if (Remote->ErrorIds.Contains(Ids[Index]))
			{
				OutError = TEXT("fake: item error");
				continue;
			}
			const FSharedBuffer* Data = Remote->Content.Find(Ids[Index]);
			const bool bFound = Data && (!bRead || !Data->IsNull());
			OutStatus[Index] = bFound ? ELoreItemStatus::Found : ELoreItemStatus::NotFound;
			OutData[Index] = bFound ? *Data : FSharedBuffer();
		}
		return true;
	}

	const TSharedRef<FFakeLoreRemote> Remote;
	bool bClosed = false;
};

/** Stands in for Lore: every OpenSession hands out a new session on Remote. */
class FFakeLoreService final : public ILoreService
{
public:
	/** Lore is unavailable, for this reason, when not empty. */
	FString UnavailableReason;
	ELoreLoginState LoginState = ELoreLoginState::LoggedIn;
	/** The browser login fails with this when not empty. */
	FString LoginError;
	/** OpenSession fails with this when not empty. */
	FString OpenError;
	/** When set, OpenSession waits on it first. */
	FEvent* OpenGate = nullptr;
	/** When set, LoginInteractive triggers the first and waits on the second, so a test can hold a login open. */
	FEvent* LoginEntered = nullptr;
	FEvent* LoginGate = nullptr;
	TSharedRef<FFakeLoreRemote> Remote = MakeShared<FFakeLoreRemote>();
	FString LastRemoteUrl;
	FString LastRepositoryName;
	std::atomic<int32> LoginStateCalls{ 0 };
	std::atomic<int32> LoginCalls{ 0 };
	std::atomic<int32> OpenCalls{ 0 };

	virtual bool IsAvailable(FString& OutReason) override
	{
		OutReason = UnavailableReason;
		return UnavailableReason.IsEmpty();
	}

	virtual ELoreLoginState GetLoginState(const FString& RemoteUrl) override
	{
		++LoginStateCalls;
		return LoginState;
	}

	virtual bool LoginInteractive(const FString& RemoteUrl, FString& OutError) override
	{
		++LoginCalls;
		if (LoginEntered)
		{
			LoginEntered->Trigger();
		}
		if (LoginGate)
		{
			LoginGate->Wait();
		}
		OutError = LoginError;
		return LoginError.IsEmpty();
	}

	virtual TSharedPtr<ILoreSession> OpenSession(const FString& RemoteUrl, const FString& RepositoryName, FString& OutError) override
	{
		++OpenCalls;
		if (OpenGate)
		{
			OpenGate->Wait();
		}
		LastRemoteUrl = RemoteUrl;
		LastRepositoryName = RepositoryName;
		if (!OpenError.IsEmpty())
		{
			OutError = OpenError;
			return nullptr;
		}
		return MakeShared<FFakeLoreSession>(Remote);
	}
};

/** Fake clock, a runner that either runs jobs inline or queues them for RunPending(), and captured side effects. */
struct FLoreConnectionTestEnv
{
	FFakeLoreService Service;
	bool bInteractive = false;
	double Clock = 0.0;
	/** When true, RunAsync queues jobs until RunPending(); otherwise it runs them inline. */
	bool bManualRunner = false;
	int32 JobsStarted = 0;
	TArray<TUniqueFunction<void()>> Pending;
	TArray<FString> ShownFailures;
	int32 NotificationCount = 0;
	int32 NotificationHideCount = 0;

	void RunPending()
	{
		TArray<TUniqueFunction<void()>> Jobs = MoveTemp(Pending);
		Pending.Reset();
		for (TUniqueFunction<void()>& Job : Jobs)
		{
			Job();
		}
	}

	FLoreConnectionEnvironment Make()
	{
		FLoreConnectionEnvironment Env;
		Env.Service = &Service;
		Env.IsInteractive = [this]() { return bInteractive; };
		Env.Now = [this]() { return Clock; };
		Env.RunAsync = [this](TUniqueFunction<void()> Job)
		{
			++JobsStarted;
			if (bManualRunner)
			{
				Pending.Add(MoveTemp(Job));
			}
			else
			{
				Job();
			}
		};
		Env.ShowLoginNotification = [this](const FText&, TUniqueFunction<void()>) { ++NotificationCount; };
		Env.HideLoginNotification = [this]() { ++NotificationHideCount; };
		Env.ShowFailure = [this](const FText& Message, bool) { ShownFailures.Add(Message.ToString()); };
		return Env;
	}
};

} // namespace UE::Virtualization

#endif // WITH_DEV_AUTOMATION_TESTS
