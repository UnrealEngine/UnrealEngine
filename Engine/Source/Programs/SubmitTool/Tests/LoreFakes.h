// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Fakes for the seams the Lore work runs through: the source control bus, the changelist and the
// review backend. They hold no state beyond what a test sets and record what was asked of them.

#if WITH_LOW_LEVEL_TESTS

#include "CoreMinimal.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Logic/Services/Interfaces/IReviewService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Dom/JsonObject.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/LoreAttributes.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/LoreWebApi.h"
#include "Misc/CommandLine.h"
#include "Models/ModelInterface.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tasks/Task.h"

#include <atomic>

namespace LoreTestFakes
{
	// Answers every query at once and fails every command; ProviderName picks the path the model takes.
	class FFakeSourceControlService final : public ISTSourceControlService
	{
	public:
		explicit FFakeSourceControlService(const FString& InProviderName, const FString& InStreamName = FString())
			: ProviderName(InProviderName)
			, StreamName(InStreamName)
		{
		}

		virtual void InitializeParameters(const FSubmitToolParameters& InParameters) override { ++InitializeCalls; }
		virtual FString GetProviderName() const override { return ProviderName; }

		virtual void GetUsers(const FOnUsersGet::FDelegate& Callback) override { Callback.ExecuteIfBound(Users); }
		virtual void GetGroups(const FOnGroupsGet::FDelegate& Callback) override { Callback.ExecuteIfBound(Groups); }
		virtual void GetUsersAndGroups(const FOnUsersAndGroupsGet::FDelegate& Callback) override { Callback.ExecuteIfBound(Users, Groups); }

		virtual UE::Tasks::TTask<bool> DownloadFiles(TArray<FString>&& FilePaths, TSharedPtr<TMap<FString, FSharedBuffer>> OutFileBuffers, bool bSilentErrors = false) override
		{
			return UE::Tasks::MakeCompletedTask<bool>(false);
		}
		virtual const TArray<TSharedPtr<FUserData>>& GetRecentUsers() const override { return RecentUsers; }
		virtual void AddRecentUser(TSharedPtr<FUserData>& User) override {}
		virtual const TArray<TSharedPtr<FString>>& GetRecentGroups() const override { return RecentGroups; }
		virtual void AddRecentGroup(TSharedPtr<FString>& Group) override {}
		virtual TSharedPtr<FUserData> GetUserDataFromCache(const FString& Username) const override { return nullptr; }

		virtual const TArray<FSCCStream*>& GetClientStreams() const override { return ClientStreams; }
		virtual const FSCCStream* GetSCCStream(const FString& InStreamName) override { return nullptr; }
		virtual const FString GetRootStreamName() override { return FString(); }
		virtual const FString GetCurrentStreamName() override { return StreamName; }
		virtual int32 GetDepotStreamDepth(const FString& InDepotName) override { return 0; }
		virtual FAuthTicket GetAuthTicket() override { return FAuthTicket(); }
		virtual void RequestCancel() override {}
		virtual bool CanCancel() const override { return false; }
		virtual bool IsBusy() const override { return false; }

		int32 GetCommandCount() const { return CommandCount.load(); }
		int32 GetInitializeCalls() const { return InitializeCalls; }

	protected:
		// Runs on task threads.
		virtual bool RunCommandInternal(FSCCommand& InCommand) override
		{
			++CommandCount;
			InCommand.Results.ErrorMessages.Add(FText::FromString(TEXT("fake source control: commands are not run")));
			return false;
		}

	private:
		const FString ProviderName;
		const FString StreamName;
		std::atomic<int32> CommandCount = 0;
		int32 InitializeCalls = 0;
		TArray<TSharedPtr<FUserData>> Users;
		TArray<TSharedPtr<FString>> Groups;
		TArray<TSharedPtr<FUserData>> RecentUsers;
		TArray<TSharedPtr<FString>> RecentGroups;
		TArray<FSCCStream*> ClientStreams;
	};

	// A ready changelist with a fixed description and file list; Submit completes with bSubmitSucceeds.
	class FFakeChangelistService final : public IChangelistService
	{
	public:
		virtual const FString GetCLID() const override { return CLID; }
		virtual const FString GetUserFacingId() const override { return CLID; }
		virtual FText GetUserFacingIdLabel() const override { return FText::FromString(TEXT("Fake")); }
		virtual FString BuildIncrementalCacheKey() const override { return CLID; }

		virtual const FString& GetCLDescription() override { return Description; }
		virtual bool SetCLDescription(const FString& NewDescription, bool bNotifyEvent = false) override
		{
			Description = NewDescription;
			return true;
		}
		virtual const TArray<FSCFileRef>& GetFilesInCL() const override { return Files; }
		virtual const TArray<FSCFileRef>& GetShelvedFilesInCL() const override { return NoFiles; }
		virtual bool HasShelvedFiles() const override { return false; }
		virtual bool HasP4OperationsRunning() const override { return false; }
		virtual bool IsChangelistReady() const override { return true; }
		virtual bool IsShelfReady() const override { return true; }
		virtual bool IsShelfComplete() const override { return true; }
		virtual const TMap<FString, FString>& GetOpenFilesInChangelists() const override { return NoOpenFiles; }

		virtual void Init() override {}
		virtual void Submit(const FString& InDescriptionAddendum = TEXT(""), TFunction<void(const FSCCommand&)> OnComplete = nullptr) override
		{
			++SubmitCalls;
			Complete(TEXT("submit"), bSubmitSucceeds, OnComplete);
		}
		virtual void CreateCLFromDefaultCL() override {}
		virtual void FetchChangelistDataAsync() override {}
		virtual void RevertUnchangedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override { Complete(TEXT("revert"), true, OnComplete); }
		virtual void UpdateP4CLDescription() override {}
		virtual void UpdateP4CLDescriptionSynchronously() override {}
		virtual void DeleteShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override { Complete(TEXT("shelve"), false, OnComplete); }
		virtual void ReplaceShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override { Complete(TEXT("shelve"), false, OnComplete); }
		virtual void CreateShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override { Complete(TEXT("shelve"), false, OnComplete); }
		virtual void UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(const FSCCommand&)> OnComplete = nullptr) override { Complete(TEXT("shelve"), false, OnComplete); }
		virtual void CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete) override
		{
			if (OnComplete)
			{
				OnComplete(true, TArray<FString>());
			}
		}
		virtual void EnsureShelfIsCurrent(TFunction<void(bool)> OnShelfReady = nullptr) override
		{
			if (OnShelfReady)
			{
				OnShelfReady(true);
			}
		}
		virtual void RefreshShelvedDigests(TFunction<void(bool)> OnComplete) override
		{
			if (OnComplete)
			{
				OnComplete(true);
			}
		}
		virtual void CancelP4Operations() override {}

		FString CLID;
		FString Description;
		TArray<FSCFileRef> Files;
		bool bSubmitSucceeds = true;
		int32 SubmitCalls = 0;

	private:
		static void Complete(const TCHAR* InCommand, bool bInSuccess, TFunction<void(const FSCCommand&)>& OnComplete)
		{
			if (OnComplete)
			{
				FSCCommand Command(InCommand, TArray<FString>());
				Command.bSuccess = bInSuccess;
				OnComplete(Command);
			}
		}

		const TArray<FSCFileRef> NoFiles;
		const TMap<FString, FString> NoOpenFiles;
	};

	// Completes CreateReview at once with the configured outcome and records the request.
	class FFakeReviewService final : public IReviewService
	{
	public:
		virtual void FetchReview(const OnGetReviewComplete& OnComplete) override
		{
			++FetchCalls;
			bStateKnown = true;
			OnComplete.ExecuteIfBound(Review, FString());
		}
		virtual void CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete) override
		{
			++CreateCalls;
			LastReviewers = InReviewers;
			Outcome.bAttempted = true;
			OnComplete.ExecuteIfBound(Outcome.bSucceeded, Outcome.ErrorMessage);
		}
		virtual void UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription) override
		{
			LastDescription = InDescription;
			OnComplete.ExecuteIfBound(true);
		}
		virtual const TUniquePtr<FSwarmReview>& GetReview() const override { return Review; }
		virtual bool IsReviewStateKnown() const override { return bStateKnown; }
		virtual bool IsReviewFetchInFlight() const override { return false; }
		virtual bool GetCurrentReviewUrl(FString& OutUrl) const override
		{
			OutUrl = Outcome.Url;
			return !Outcome.Url.IsEmpty();
		}
		virtual bool GetReviewForBranch(const FString& InBranch, FString& OutUrl, FString& OutBackendId) const override
		{
			OutUrl = BranchReviewUrl;
			OutBackendId = BranchReviewId;
			return !BranchReviewUrl.IsEmpty();
		}
		virtual FString BuildReviewURL(const FString& InReviewId) const override { return TEXT("fake-review://") + InReviewId; }
		virtual void CancelOperations() override {}
		virtual bool IsRequestRunning() const override { return false; }
		virtual const TArray<FString> GetUsersInSwarmTag() const override { return TArray<FString>(); }
		virtual FReviewOutcome GetLastOutcome() const override { return Outcome; }

		FReviewOutcome Outcome;
		// What GetReviewForBranch answers for any branch; empty: no change request known.
		FString BranchReviewUrl;
		FString BranchReviewId;
		TUniquePtr<FSwarmReview> Review;
		TArray<FString> LastReviewers;
		FString LastDescription;
		int32 CreateCalls = 0;
		int32 FetchCalls = 0;
		bool bStateKnown = false;
	};

	// Answers each Post with the next queued response, at once or (bDefer) when the test says so, and
	// records the method, body and token. An empty queue answers as never connected.
	class FFakeLoreWebApiTransport final : public ILoreWebApiTransport
	{
	public:
		struct FCall
		{
			FString Method;
			FString Body;
			FString Token;
			TSharedPtr<FJsonObject> Json;
		};

		virtual void Post(const FString& InUrl, const FString& InBody, const FString& InToken, float InTimeoutSeconds, FOnLoreWebApiResponse InOnComplete) override
		{
			FCall& Call = Calls.AddDefaulted_GetRef();
			InUrl.Split(TEXT("/"), nullptr, &Call.Method, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			Call.Body = InBody;
			Call.Token = InToken;
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InBody), Call.Json);
			Urls.Add(InUrl);
			Timeouts.Add(InTimeoutSeconds);

			FLoreWebApiResponse Response;
			if (const FLoreWebApiResponse* Fixed = MethodResponses.Find(Call.Method))
			{
				Response = *Fixed;
			}
			else if (!Responses.IsEmpty())
			{
				Response = Responses[0];
				Responses.RemoveAt(0);
			}
			if (bDefer)
			{
				Pending.Add({ MoveTemp(InOnComplete), Response });
				return;
			}
			InOnComplete(Response);
		}

		virtual void CancelAll() override
		{
			++CancelCalls;
			Pending.Reset();
		}

		void Queue(int32 InStatus, const FString& InBody)
		{
			FLoreWebApiResponse Response;
			Response.bConnected = true;
			Response.Status = InStatus;
			Response.Body = InBody;
			Responses.Add(Response);
		}
		void QueueDisconnected() { Responses.Add(FLoreWebApiResponse()); }
		// Every call of InMethod gets this answer, ahead of the queue.
		void AnswerMethod(const FString& InMethod, int32 InStatus, const FString& InBody)
		{
			FLoreWebApiResponse& Response = MethodResponses.Add(InMethod);
			Response.bConnected = true;
			Response.Status = InStatus;
			Response.Body = InBody;
		}

		// Answers the oldest deferred request; false when none is waiting.
		bool CompleteNext()
		{
			if (Pending.IsEmpty())
			{
				return false;
			}
			TPair<FOnLoreWebApiResponse, FLoreWebApiResponse> Next = MoveTemp(Pending[0]);
			Pending.RemoveAt(0);
			Next.Key(Next.Value);
			return true;
		}

		FString Method(int32 InIndex) const { return Calls.IsValidIndex(InIndex) ? Calls[InIndex].Method : FString(); }
		TArray<FString> Methods() const
		{
			TArray<FString> Result;
			for (const FCall& Call : Calls)
			{
				Result.Add(Call.Method);
			}
			return Result;
		}
		FString StringField(int32 InIndex, const TCHAR* InField) const
		{
			FString Value;
			if (Calls.IsValidIndex(InIndex) && Calls[InIndex].Json.IsValid())
			{
				Calls[InIndex].Json->TryGetStringField(InField, Value);
			}
			return Value;
		}

		bool bDefer = false;
		TArray<FLoreWebApiResponse> Responses;
		TMap<FString, FLoreWebApiResponse> MethodResponses;
		TArray<TPair<FOnLoreWebApiResponse, FLoreWebApiResponse>> Pending;
		TArray<FCall> Calls;
		TArray<FString> Urls;
		TArray<float> Timeouts;
		int32 CancelCalls = 0;
	};

	// Stands in for the LoreCore token and branch id lookup. Answers at once unless bDefer.
	struct FFakeLoreWebApiAccess
	{
		FLoreWebApiAccess Access;
		bool bDefer = false;
		TArray<TPair<TArray<FString>, FOnLoreWebApiAccess>> Pending;
		TArray<TArray<FString>> Requests;

		static TSharedRef<FFakeLoreWebApiAccess> Make(const FString& InUserId, const TMap<FString, FString>& InBranchIds)
		{
			TSharedRef<FFakeLoreWebApiAccess> Fake = MakeShared<FFakeLoreWebApiAccess>();
			Fake->Access.Token = TEXT("test-token");
			Fake->Access.UserId = InUserId;
			Fake->Access.BranchIds = InBranchIds;
			return Fake;
		}

		static FLoreWebApiAccessResolver MakeResolver(const TSharedRef<FFakeLoreWebApiAccess>& InFake)
		{
			return [InFake](const TArray<FString>& InBranchNames, FOnLoreWebApiAccess InOnComplete)
			{
				InFake->Requests.Add(InBranchNames);
				if (InFake->bDefer)
				{
					InFake->Pending.Add({ InBranchNames, MoveTemp(InOnComplete) });
					return;
				}
				InOnComplete(InFake->Answer(InBranchNames));
			};
		}

		// Only the requested names, as the LoreCore lookup answers.
		FLoreWebApiAccess Answer(const TArray<FString>& InBranchNames) const
		{
			FLoreWebApiAccess Result = Access;
			Result.BranchIds.Reset();
			for (const FString& Name : InBranchNames)
			{
				if (const FString* Id = Access.BranchIds.Find(Name))
				{
					Result.BranchIds.Add(Name, *Id);
				}
			}
			return Result;
		}

		bool CompleteNext()
		{
			if (Pending.IsEmpty())
			{
				return false;
			}
			TPair<TArray<FString>, FOnLoreWebApiAccess> Next = MoveTemp(Pending[0]);
			Pending.RemoveAt(0);
			Next.Value(Answer(Next.Key));
			return true;
		}
	};

	// Puts back the process-wide state models read and change: the app state, the command line, the
	// Lore changelist backend and the attribute and change request transports. Construct one before a model and keep it alive until the model is gone.
	struct FScopedModelState
	{
		FScopedModelState() { Reset(); }
		~FScopedModelState() { Reset(); }
		static void Reset()
		{
			FModelInterface::ResetState();
			FCommandLine::Set(TEXT(""));
			FLoreChangelistService::SetBackendOverride(nullptr);
			FLoreAttributeService::SetTransportOverride(nullptr, nullptr);
			FCrowdReviewService::SetTransportOverride(nullptr, nullptr);
		}
	};

	// Pumps the game thread and the ticker until InDone is true for 10 frames in a row. False when the
	// deadline passed first.
	inline bool PumpUntil(TFunctionRef<bool()> InDone, double InTimeoutSeconds = 30.0)
	{
		const double Deadline = FPlatformTime::Seconds() + InTimeoutSeconds;
		int32 QuietFrames = 0;
		while (QuietFrames < 10)
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return false;
			}
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(0.02f);
			QuietFrames = InDone() ? QuietFrames + 1 : 0;
			FPlatformProcess::Sleep(0.01f);
		}
		return true;
	}

	// Drains the task-thread work and game-thread continuations the changelist service queued; they bind
	// raw pointers to the model's services. False when the service was still busy at the deadline.
	inline bool DrainModel(FModelInterface& InModel, double InTimeoutSeconds = 30.0)
	{
		const TSharedPtr<IChangelistService> Changelist = InModel.GetServiceProvider()->GetService<IChangelistService>();
		return PumpUntil([&Changelist]() { return !Changelist.IsValid() || !Changelist->HasP4OperationsRunning(); }, InTimeoutSeconds);
	}
}

#endif // WITH_LOW_LEVEL_TESTS
