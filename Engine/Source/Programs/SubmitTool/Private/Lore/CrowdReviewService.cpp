// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/CrowdReviewService.h"

#include "CommandLine/CmdLineParameters.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Lore/LoreOfficialBranch.h"
#include "Lore/LoreUserDirectory.h"
#include "Models/Tag.h"

namespace CrowdReviewServicePrivate
{
	TSharedPtr<ILoreWebApiTransport> TransportOverride;
	FLoreWebApiAccessResolver AccessResolverOverride;

	const TCHAR* StateDraft = TEXT("CHANGE_REQUEST_STATE_DRAFT");
	const TCHAR* StateOpen = TEXT("CHANGE_REQUEST_STATE_OPEN");
	const TCHAR* StateMerging = TEXT("CHANGE_REQUEST_STATE_MERGING");
	const TCHAR* StateMerged = TEXT("CHANGE_REQUEST_STATE_MERGED");
	const TCHAR* StateClosed = TEXT("CHANGE_REQUEST_STATE_CLOSED");

	FCrowdChangeRequest::EState ParseState(const FString& InName)
	{
		using EState = FCrowdChangeRequest::EState;
		if (InName.Equals(StateDraft))
		{
			return EState::Draft;
		}
		if (InName.Equals(StateOpen))
		{
			return EState::Open;
		}
		if (InName.Equals(StateMerging))
		{
			return EState::Merging;
		}
		if (InName.Equals(StateMerged))
		{
			return EState::Merged;
		}
		if (InName.Equals(StateClosed))
		{
			return EState::Closed;
		}
		// A state this client does not know is treated as blocking a second change request.
		return EState::Active;
	}

	TArray<TSharedPtr<FJsonValue>> MakeStringArray(const TArray<FString>& InValues)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& Value : InValues)
		{
			Values.Add(MakeShared<FJsonValueString>(Value));
		}
		return Values;
	}

	int64 ParseSequence(const TSharedPtr<FJsonValue>& InValue)
	{
		if (!InValue.IsValid())
		{
			return 0;
		}
		FString Text;
		if (InValue->Type == EJson::String && InValue->TryGetString(Text) && Text.IsNumeric())
		{
			return FCString::Atoi64(*Text);
		}
		double Number = 0.0;
		return InValue->TryGetNumber(Number) ? static_cast<int64>(Number) : 0;
	}
}

FString FCrowdChangeRequest::GetStateName() const
{
	switch (State)
	{
	case EState::Draft:
		return TEXT("draft");
	case EState::Open:
		return TEXT("open");
	case EState::Merging:
		return TEXT("merging");
	case EState::Merged:
		return TEXT("merged");
	case EState::Closed:
		return TEXT("closed");
	default:
		return TEXT("active");
	}
}

bool FCrowdChangeRequest::HasReviewer(const FString& InUserId) const
{
	return Reviewers.ContainsByPredicate([&InUserId](const FReviewer& Reviewer) { return Reviewer.UserId.Equals(InUserId, ESearchCase::IgnoreCase); });
}

FCrowdReviewService::FCrowdReviewService(const FLoreParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider)
	: FCrowdReviewService(InParameters, InServiceProvider,
		CrowdReviewServicePrivate::TransportOverride.IsValid() ? CrowdReviewServicePrivate::TransportOverride.ToSharedRef() : StaticCastSharedRef<ILoreWebApiTransport>(MakeShared<FLoreWebApiHttpTransport>()),
		CrowdReviewServicePrivate::AccessResolverOverride)
{
	if (!CrowdReviewServicePrivate::TransportOverride.IsValid())
	{
		FString RootDir;
		FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::RootDir, RootDir);
		AccessResolver = FLoreWebApiAccessQuery::MakeResolver(RootDir, InParameters.RequestTimeoutSeconds);
	}
}

void FCrowdReviewService::SetTransportOverride(TSharedPtr<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver)
{
	CrowdReviewServicePrivate::TransportOverride = MoveTemp(InTransport);
	CrowdReviewServicePrivate::AccessResolverOverride = MoveTemp(InAccessResolver);
}

FCrowdReviewService::FCrowdReviewService(const FLoreParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider, TSharedRef<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver)
	: Parameters(InParameters)
	, ServiceProvider(InServiceProvider)
	, Client(InTransport, InParameters.WebApiUrl, InParameters.RequestTimeoutSeconds)
	, AccessResolver(MoveTemp(InAccessResolver))
{
}

FCrowdReviewService::~FCrowdReviewService()
{
	// The client cancels its requests; the access lookup checks AliveToken.
	++Generation;
}

void FCrowdReviewService::FetchReview(const OnGetReviewComplete& OnComplete)
{
	FetchReviewFor(CurrentBranch(), OnComplete);
}

void FCrowdReviewService::FetchReviewFor(const FString& InCompareBranch, const OnGetReviewComplete& OnComplete)
{
	const FString Base = GetBaseBranch();
	if (InCompareBranch.IsEmpty() || Base.IsEmpty() || !Client.IsConfigured() || Parameters.RepositoryId.IsEmpty())
	{
		// Nothing to look up with, so the state is as known as it will get.
		bReviewFetchCompleted = true;
		OnComplete.ExecuteIfBound(Review, TEXT("No branch, base branch, web API URL or repository id configured to look up a change request with."));
		return;
	}

	if (InCompareBranch.Equals(Base))
	{
		bReviewFetchCompleted = true;
		OnComplete.ExecuteIfBound(Review, FString::Printf(TEXT("Branch '%s' is the review base branch and has no change request of its own."), *InCompareBranch));
		return;
	}

	if (bFetchInFlight || bWriteInFlight)
	{
		OnComplete.ExecuteIfBound(Review, TEXT("A change request operation is already running."));
		return;
	}

	const uint32 OperationGeneration = BeginOperation();
	bFetchInFlight = true;
	bReviewFetchCompleted = false;
	PendingFetchComplete = OnComplete;

	// Known even when the lookup failed: nothing fetches again. CreateReview does not use this state to
	// decide on creation: it lists before it creates and reuses the change request on AlreadyExists.
	const auto Finish = [this](const FString& InError)
	{
		bFetchInFlight = false;
		bReviewFetchCompleted = true;
		const OnGetReviewComplete Callback = PendingFetchComplete;
		PendingFetchComplete.Unbind();
		Callback.ExecuteIfBound(Review, InError);
	};

	ResolveAccess(OperationGeneration, { InCompareBranch, Base }, [this, OperationGeneration, InCompareBranch, Base, Finish](const FLoreWebApiAccess& InAccess)
	{
		const FString* CompareId = InAccess.BranchIds.Find(InCompareBranch);
		const FString* BaseId = InAccess.BranchIds.Find(Base);
		if (!InAccess.IsValid() || CompareId == nullptr || BaseId == nullptr)
		{
			const FString Error = FString::Printf(TEXT("Could not look up the change request for '%s' -> '%s': %s."), *InCompareBranch, *Base, *InAccess.Error);
			UE_LOGF(LogSubmitToolDebug, Log, "Lore: %ls", *Error);
			Finish(Error);
			return;
		}

		ListActive(OperationGeneration, *BaseId, *CompareId, [this, OperationGeneration, InCompareBranch, Base, Finish](const FLoreWebApiResult& InResult, bool bInListed, TArray<FCrowdChangeRequest>&& InChangeRequests)
		{
			if (!bInListed)
			{
				const FString Error = Client.DescribeFailure(FLoreWebApiClient::ListChangeRequests, InResult);
				UE_LOGF(LogSubmitToolDebug, Log, "Lore: could not look up the change request for '%ls' -> '%ls': %ls", *InCompareBranch, *Base, *Error);
				Finish(Error);
				return;
			}

			if (InChangeRequests.Num() > 0)
			{
				const FCrowdChangeRequest Found = InChangeRequests[0];
				UE_LOGF(LogSubmitToolDebug, Log, "Lore: branch '%ls' has %ls change request #%d into '%ls'.", *InCompareBranch, *Found.GetStateName(), Found.Sequence, *Base);
				if (!UserDirectory.IsValid() || Found.Reviewers.IsEmpty())
				{
					SetReview(Found, InCompareBranch);
					Finish(FString());
					return;
				}

				// Logins first: #rb takes the logins of the reviewers who approved.
				TArray<FString> UserIds = { Found.AuthorUserId };
				for (const FCrowdChangeRequest::FReviewer& Reviewer : Found.Reviewers)
				{
					UserIds.Add(Reviewer.UserId);
				}
				UserDirectory->ResolveLogins(UserIds, [this, Alive = TWeakPtr<bool>(AliveToken), OperationGeneration, Found, InCompareBranch, Finish](const TMap<FString, FString>&)
				{
					if (!Alive.IsValid() || !IsCurrent(OperationGeneration))
					{
						return;
					}
					SetReview(Found, InCompareBranch);
					Finish(FString());
				});
			}
			else
			{
				Review.Reset();
				ReviewChangeRequestId.Reset();
				ReviewBranch.Reset();
				Finish(FString::Printf(TEXT("No open change request for '%s' -> '%s'."), *InCompareBranch, *Base));
			}
		});
	});
}

void FCrowdReviewService::CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete)
{
	CreateReviewFor(CurrentBranch(), CurrentDescription(), InReviewers, OnComplete);
}

void FCrowdReviewService::CreateReviewFor(const FString& InCompareBranch, const FString& InDescription, const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete, bool bInUpdateExisting)
{
	if (bWriteInFlight)
	{
		// The outcome of the running request is left untouched.
		UE_LOGF(LogSubmitToolDebug, Warning, "Lore: a change request is already being created or updated, request ignored.");
		OnComplete.ExecuteIfBound(false, TEXT("A change request operation is already running."));
		return;
	}

	const FString Base = GetBaseBranch();

	LastOutcome = FReviewOutcome();
	LastOutcome.bAttempted = true;
	if (!Base.IsEmpty() && !InCompareBranch.IsEmpty())
	{
		LastOutcome.FallbackCreateUrl = BuildCreateReviewURL(Base, InCompareBranch);
	}

	FString Title;
	FString Body;
	SplitDescription(InDescription, Title, Body);

	if (!Client.IsConfigured())
	{
		FailCreate(TEXT("No Lore Web API configured ([SubmitTool.Lore] WebApiUrl)."), OnComplete);
		return;
	}
	if (Parameters.RepositoryId.IsEmpty())
	{
		FailCreate(TEXT("No repository id configured ([SubmitTool.Lore] RepositoryId)."), OnComplete);
		return;
	}
	if (Base.IsEmpty())
	{
		FailCreate(TEXT("No base branch: [SubmitTool.Lore] ReviewBaseBranch is empty and the current branch has no known parent branch to merge into. Set ReviewBaseBranch."), OnComplete);
		return;
	}
	if (InCompareBranch.IsEmpty())
	{
		FailCreate(TEXT("The current branch is unknown."), OnComplete);
		return;
	}
	if (InCompareBranch.Equals(Base))
	{
		FailCreate(FString::Printf(TEXT("Branch '%s' is the review base branch; a change request needs a different branch."), *Base), OnComplete);
		return;
	}
	if (Title.IsEmpty())
	{
		FailCreate(TEXT("The description is empty; its first line is the change request title."), OnComplete);
		return;
	}

	if (bFetchInFlight)
	{
		CancelFetch(TEXT("Superseded by a change request creation."));
	}

	const FCreateRef Create = MakeShared<FCreateRequest>();
	Create->Generation = BeginOperation();
	Create->CompareBranch = InCompareBranch;
	Create->BaseBranch = Base;
	Create->Title = Title;
	Create->Body = Body;
	Create->bUpdateExisting = bInUpdateExisting || Parameters.bUpdateReviewOnResubmit;
	Create->bRequireUpdate = bInUpdateExisting;
	Create->OnComplete = OnComplete;
	for (const FString& Reviewer : InReviewers)
	{
		const FString Name = NormalizeReviewer(Reviewer);
		if (!Name.IsEmpty() && !Create->Reviewers.Contains(Name))
		{
			if (Create->Reviewers.Num() == MaxReviewers)
			{
				Create->Warnings.Add(FString::Printf(TEXT("Only the first %d reviewers were assigned."), MaxReviewers));
				break;
			}
			Create->Reviewers.Add(Name);
		}
	}

	bWriteInFlight = true;
	PendingCreateComplete = OnComplete;

	ResolveAccess(Create->Generation, { InCompareBranch, Base }, [this, Create](const FLoreWebApiAccess& InAccess)
	{
		if (!InAccess.IsValid())
		{
			FailCreate(FString::Printf(TEXT("Could not authenticate to the Lore Web API: %s."), *InAccess.Error), Create->OnComplete);
			return;
		}
		const FString* CompareId = InAccess.BranchIds.Find(Create->CompareBranch);
		const FString* BaseId = InAccess.BranchIds.Find(Create->BaseBranch);
		if (CompareId == nullptr || BaseId == nullptr)
		{
			FailCreate(FString::Printf(TEXT("Could not read the ids of '%s' and '%s': %s."), *Create->CompareBranch, *Create->BaseBranch, *InAccess.Error), Create->OnComplete);
			return;
		}
		Create->CompareBranchId = *CompareId;
		Create->BaseBranchId = *BaseId;
		Create->UserId = InAccess.UserId;

		// Look first so a branch with an active change request reuses it; the create still handles
		// AlreadyExists for one opened in between.
		ListActive(Create->Generation, Create->BaseBranchId, Create->CompareBranchId, [this, Create](const FLoreWebApiResult& InResult, bool bInListed, TArray<FCrowdChangeRequest>&& InChangeRequests)
		{
			if (bInListed && InChangeRequests.Num() > 0)
			{
				const FCrowdChangeRequest Found = InChangeRequests[0];
				ResolveReviewers(Create, 0, [this, Create, Found]() { ReuseExisting(Create, Found); });
				return;
			}
			if (!bInListed)
			{
				UE_LOGF(LogSubmitToolDebug, Warning, "Lore: listing change requests for '%ls' failed, creating one anyway: %ls", *Create->CompareBranch, *Client.DescribeFailure(FLoreWebApiClient::ListChangeRequests, InResult));
			}
			ResolveReviewers(Create, 0, [this, Create]() { CreateNew(Create); });
		});
	});
}

void FCrowdReviewService::ResolveReviewers(FCreateRef InCreate, int32 InIndex, TFunction<void()> InOnComplete)
{
	if (InIndex >= InCreate->Reviewers.Num())
	{
		InOnComplete();
		return;
	}

	const FString Name = InCreate->Reviewers[InIndex];
	const auto AddId = [InCreate](const FString& InId)
	{
		if (!InId.Equals(InCreate->UserId, ESearchCase::IgnoreCase) && !InCreate->ReviewerIds.Contains(InId))
		{
			InCreate->ReviewerIds.Add(InId);
		}
	};

	if (IsUserId(Name))
	{
		AddId(Name.ToLower());
		ResolveReviewers(InCreate, InIndex + 1, MoveTemp(InOnComplete));
		return;
	}

	Call(InCreate->Generation, FLoreWebApiClient::FindUser, BuildFindUserRequest(Parameters.RepositoryId, Name), [this, InCreate, InIndex, Name, AddId, OnComplete = MoveTemp(InOnComplete)](const FLoreWebApiResult& InResult) mutable
	{
		const FString Id = InResult.IsSuccess() ? ParseFoundUserId(InResult.Json) : FString();
		if (!Id.IsEmpty())
		{
			AddId(Id);
		}
		else
		{
			InCreate->Warnings.Add(InResult.IsSuccess()
				? FString::Printf(TEXT("Reviewer '%s' was not added: no user with that login has access to the repository."), *Name)
				: FString::Printf(TEXT("Reviewer '%s' was not added: %s"), *Name, *Client.DescribeFailure(FLoreWebApiClient::FindUser, InResult)));
		}
		ResolveReviewers(InCreate, InIndex + 1, MoveTemp(OnComplete));
	});
}

void FCrowdReviewService::CreateNew(FCreateRef InCreate)
{
	UE_LOGF(LogSubmitToolDebug, Log, "Lore: creating a change request '%ls' -> '%ls' with %d reviewer(s).", *InCreate->CompareBranch, *InCreate->BaseBranch, InCreate->ReviewerIds.Num());

	const TSharedRef<FJsonObject> Request = BuildCreateRequest(Parameters.RepositoryId, InCreate->BaseBranchId, InCreate->CompareBranchId, InCreate->Title, InCreate->Body, InCreate->ReviewerIds);
	Call(InCreate->Generation, FLoreWebApiClient::CreateChangeRequest, Request, [this, InCreate](const FLoreWebApiResult& InResult)
	{
		FCrowdChangeRequest Created;
		const TSharedPtr<FJsonObject>* ChangeRequest = nullptr;
		if (InResult.IsSuccess() && InResult.Json->TryGetObjectField(TEXT("changeRequest"), ChangeRequest) && ParseChangeRequest(*ChangeRequest, Created))
		{
			CompleteCreate(InCreate, Created, false);
		}
		else if (InResult.HasCode(TEXT("already_exists")))
		{
			ReuseAfterExistsError(InCreate, InResult);
		}
		else
		{
			FailCreate(Client.DescribeFailure(FLoreWebApiClient::CreateChangeRequest, InResult), InCreate->OnComplete);
		}
	});
}

void FCrowdReviewService::ReuseAfterExistsError(FCreateRef InCreate, const FLoreWebApiResult& InResult)
{
	UE_LOGF(LogSubmitToolDebug, Log, "Lore: a change request '%ls' -> '%ls' already exists.", *InCreate->CompareBranch, *InCreate->BaseBranch);

	FCrowdChangeRequest Existing;
	if (ReadExistingChangeRequest(InResult, Existing))
	{
		Existing.BaseBranch = InCreate->BaseBranch;
		Existing.BaseBranchId = InCreate->BaseBranchId;
		Existing.CompareBranch = InCreate->CompareBranch;
		Existing.CompareBranchId = InCreate->CompareBranchId;
		ReuseExisting(InCreate, Existing);
		return;
	}

	ListActive(InCreate->Generation, InCreate->BaseBranchId, InCreate->CompareBranchId, [this, InCreate](const FLoreWebApiResult& InListResult, bool bInListed, TArray<FCrowdChangeRequest>&& InChangeRequests)
	{
		if (bInListed && InChangeRequests.Num() > 0)
		{
			ReuseExisting(InCreate, InChangeRequests[0]);
			return;
		}
		FailCreate(FString::Printf(TEXT("A change request '%s' -> '%s' already exists but could not be found to reuse. %s"),
			*InCreate->CompareBranch, *InCreate->BaseBranch, bInListed ? TEXT("") : *Client.DescribeFailure(FLoreWebApiClient::ListChangeRequests, InListResult)), InCreate->OnComplete);
	});
}

void FCrowdReviewService::ReuseExisting(FCreateRef InCreate, const FCrowdChangeRequest& InChangeRequest)
{
	// The change request may be someone else's, or carry text written after it was opened.
	if (!InCreate->bUpdateExisting)
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: reusing %ls change request #%d as it is; its title and description are not changed ([SubmitTool.Lore] bUpdateReviewOnResubmit is off).", *InChangeRequest.GetStateName(), InChangeRequest.Sequence);
		AssignReviewers(InCreate, InChangeRequest, 0);
		return;
	}

	UE_LOGF(LogSubmitToolDebug, Log, "Lore: reusing %ls change request #%d, updating its title and description.", *InChangeRequest.GetStateName(), InChangeRequest.Sequence);
	Call(InCreate->Generation, FLoreWebApiClient::EditChangeRequest, BuildEditRequest(InChangeRequest.Id, InCreate->Title, InCreate->Body), [this, InCreate, InChangeRequest](const FLoreWebApiResult& InResult)
	{
		if (!InResult.IsSuccess() && InCreate->bRequireUpdate)
		{
			LastOutcome.FallbackCreateUrl.Reset();
			FailCreate(FString::Printf(TEXT("Change request #%d exists, but updating its title and description failed: %s"), InChangeRequest.Sequence, *Client.DescribeFailure(FLoreWebApiClient::EditChangeRequest, InResult)), InCreate->OnComplete);
			return;
		}
		// The change request follows the pushed branch whatever happens here, so a failed edit only
		// leaves a stale title or description behind.
		if (!InResult.IsSuccess())
		{
			InCreate->Warnings.Add(FString::Printf(TEXT("Change request #%d reused, but updating its title and description failed: %s"), InChangeRequest.Sequence, *Client.DescribeFailure(FLoreWebApiClient::EditChangeRequest, InResult)));
		}
		AssignReviewers(InCreate, InChangeRequest, 0);
	});
}

void FCrowdReviewService::AssignReviewers(FCreateRef InCreate, const FCrowdChangeRequest& InChangeRequest, int32 InIndex)
{
	while (InIndex < InCreate->ReviewerIds.Num()
		&& (InChangeRequest.HasReviewer(InCreate->ReviewerIds[InIndex]) || InCreate->ReviewerIds[InIndex].Equals(InChangeRequest.AuthorUserId, ESearchCase::IgnoreCase)))
	{
		++InIndex;
	}
	if (InIndex >= InCreate->ReviewerIds.Num())
	{
		CompleteCreate(InCreate, InChangeRequest, true);
		return;
	}

	const FString UserId = InCreate->ReviewerIds[InIndex];
	Call(InCreate->Generation, FLoreWebApiClient::SetReviewer, BuildSetReviewerRequest(InChangeRequest.Id, UserId), [this, InCreate, InChangeRequest, InIndex, UserId](const FLoreWebApiResult& InResult)
	{
		if (!InResult.IsSuccess())
		{
			InCreate->Warnings.Add(FString::Printf(TEXT("Reviewer %s was not added to change request #%d: %s"), *UserId, InChangeRequest.Sequence, *Client.DescribeFailure(FLoreWebApiClient::SetReviewer, InResult)));
		}
		AssignReviewers(InCreate, InChangeRequest, InIndex + 1);
	});
}

void FCrowdReviewService::CompleteCreate(FCreateRef InCreate, const FCrowdChangeRequest& InChangeRequest, bool bInReused)
{
	SetReview(InChangeRequest, InCreate->CompareBranch);
	bReviewFetchCompleted = true;

	LastOutcome.bSucceeded = true;
	LastOutcome.bReused = bInReused;
	LastOutcome.Id = FString::FromInt(InChangeRequest.Sequence);
	LastOutcome.BackendId = InChangeRequest.Id;
	LastOutcome.Url = BuildReviewURL(LastOutcome.Id);
	LastOutcome.FallbackCreateUrl.Reset();
	LastOutcome.ErrorMessage = FString::Join(InCreate->Warnings, TEXT(" "));
	bWriteInFlight = false;
	PendingCreateComplete.Unbind();

	for (const FString& Warning : InCreate->Warnings)
	{
		UE_LOGF(LogSubmitTool, Warning, "Lore: %ls", *Warning);
	}
	UE_LOGF(LogSubmitTool, Log, "Lore: change request #%ls %ls: %ls", *LastOutcome.Id, bInReused ? TEXT("reused") : TEXT("created"), *LastOutcome.Url);
	InCreate->OnComplete.ExecuteIfBound(true, FString());
}

void FCrowdReviewService::FailCreate(const FString& InError, const OnCreateReviewComplete& OnComplete)
{
	LastOutcome.bSucceeded = false;
	LastOutcome.ErrorMessage = InError;
	bWriteInFlight = false;
	PendingCreateComplete.Unbind();

	UE_LOGF(LogSubmitTool, Warning, "Lore: change request creation failed: %ls", *InError);
	if (!LastOutcome.FallbackCreateUrl.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Warning, "Lore: create the change request by hand: %ls", *LastOutcome.FallbackCreateUrl);
	}
	OnComplete.ExecuteIfBound(false, InError);
}

void FCrowdReviewService::UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription)
{
	FString Title;
	FString Body;
	SplitDescription(InDescription, Title, Body);

	if (!Review.IsValid() || ReviewChangeRequestId.IsEmpty() || Title.IsEmpty() || !Client.IsConfigured() || bWriteInFlight || bFetchInFlight)
	{
		OnComplete.ExecuteIfBound(false);
		return;
	}

	const uint32 OperationGeneration = BeginOperation();
	const int32 Sequence = Review->Id;
	const FString ChangeRequestId = ReviewChangeRequestId;
	bWriteInFlight = true;
	PendingUpdateComplete = OnComplete;
	const auto Finish = [this](bool bInSucceeded)
	{
		bWriteInFlight = false;
		const TDelegate<void(bool)> Callback = PendingUpdateComplete;
		PendingUpdateComplete.Unbind();
		Callback.ExecuteIfBound(bInSucceeded);
	};
	ResolveAccess(OperationGeneration, {}, [this, OperationGeneration, Sequence, ChangeRequestId, Title, Body, Finish](const FLoreWebApiAccess& InAccess)
	{
		if (!InAccess.IsValid())
		{
			UE_LOGF(LogSubmitTool, Warning, "Lore: updating the description of change request #%d failed: %ls", Sequence, *InAccess.Error);
			Finish(false);
			return;
		}
		Call(OperationGeneration, FLoreWebApiClient::EditChangeRequest, BuildEditRequest(ChangeRequestId, Title, Body), [this, Sequence, Finish](const FLoreWebApiResult& InResult)
		{
			if (!InResult.IsSuccess())
			{
				UE_LOGF(LogSubmitTool, Warning, "Lore: updating the description of change request #%d failed: %ls", Sequence, *Client.DescribeFailure(FLoreWebApiClient::EditChangeRequest, InResult));
			}
			Finish(InResult.IsSuccess());
		});
	});
}

void FCrowdReviewService::CancelOperations()
{
	const OnCreateReviewComplete CreateComplete = PendingCreateComplete;
	const TDelegate<void(bool)> UpdateComplete = PendingUpdateComplete;
	PendingCreateComplete.Unbind();
	PendingUpdateComplete.Unbind();
	PendingFetchComplete.Unbind();
	bFetchInFlight = false;
	BeginOperation();
	Client.CancelAll();
	// Callers wait on these delegates (a submit completes on the create one), so a cancel must answer them.
	if (bWriteInFlight && CreateComplete.IsBound())
	{
		FailCreate(TEXT("The change request creation was cancelled before it completed."), CreateComplete);
	}
	bWriteInFlight = false;
	UpdateComplete.ExecuteIfBound(false);
}

bool FCrowdReviewService::GetCurrentReviewUrl(FString& OutUrl) const
{
	if (Review.IsValid())
	{
		OutUrl = BuildReviewURL(FString::FromInt(Review->Id));
	}

	return Review.IsValid();
}

bool FCrowdReviewService::GetReviewForBranch(const FString& InBranch, FString& OutUrl, FString& OutBackendId) const
{
	if (InBranch.IsEmpty() || !ReviewBranch.Equals(InBranch, ESearchCase::CaseSensitive) || !GetCurrentReviewUrl(OutUrl))
	{
		return false;
	}
	OutBackendId = ReviewChangeRequestId;
	return true;
}

FString FCrowdReviewService::BuildReviewURL(const FString& InReviewId) const
{
	return Parameters.ReviewUrlTemplate
		.Replace(TEXT("{Host}"), *Parameters.WebHost)
		.Replace(TEXT("{Organization}"), *Parameters.Organization)
		.Replace(TEXT("{Repository}"), *Parameters.Repository)
		.Replace(TEXT("{Id}"), *InReviewId);
}

FString FCrowdReviewService::BuildCreateReviewURL(const FString& InBaseBranch, const FString& InCompareBranch) const
{
	return Parameters.ReviewCreateUrlTemplate
		.Replace(TEXT("{Host}"), *Parameters.WebHost)
		.Replace(TEXT("{Organization}"), *Parameters.Organization)
		.Replace(TEXT("{Repository}"), *Parameters.Repository)
		.Replace(TEXT("{Base}"), *EncodeUrlComponent(InBaseBranch))
		.Replace(TEXT("{Compare}"), *EncodeUrlComponent(InCompareBranch));
}

const TArray<FString> FCrowdReviewService::GetUsersInSwarmTag() const
{
	const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	const TSharedPtr<ITagService> TagService = Provider.IsValid() ? Provider->GetService<ITagService>() : nullptr;
	if (TagService.IsValid())
	{
		for (const FTag* Tag : TagService->GetTagsArray())
		{
			if (Tag->Definition.InputSubType.Equals(TEXT("Swarm"), ESearchCase::IgnoreCase))
			{
				return Tag->GetValues();
			}
		}
	}
	return TArray<FString>();
}

TSharedRef<FJsonObject> FCrowdReviewService::BuildListRequest(const FString& InRepositoryId, const FString& InBaseBranchId, const FString& InCompareBranchId)
{
	using namespace CrowdReviewServicePrivate;
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("repositoryId"), InRepositoryId);
	Request->SetArrayField(TEXT("compareBranchIds"), MakeStringArray({ InCompareBranchId }));
	Request->SetArrayField(TEXT("baseBranchIds"), MakeStringArray({ InBaseBranchId }));
	Request->SetArrayField(TEXT("states"), MakeStringArray({ StateDraft, StateOpen, StateMerging }));
	Request->SetNumberField(TEXT("pageSize"), ListPageSize);
	return Request;
}

TSharedRef<FJsonObject> FCrowdReviewService::BuildCreateRequest(const FString& InRepositoryId, const FString& InBaseBranchId, const FString& InCompareBranchId, const FString& InTitle, const FString& InBody, const TArray<FString>& InReviewerIds)
{
	// Only fields this client means to set: the server refuses unknown ones.
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("repositoryId"), InRepositoryId);
	Request->SetStringField(TEXT("compareBranchId"), InCompareBranchId);
	Request->SetStringField(TEXT("baseBranchId"), InBaseBranchId);
	Request->SetStringField(TEXT("title"), InTitle);
	if (!InBody.IsEmpty())
	{
		Request->SetStringField(TEXT("description"), InBody);
	}
	if (!InReviewerIds.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Reviewers;
		for (const FString& UserId : InReviewerIds)
		{
			TSharedRef<FJsonObject> Reviewer = MakeShared<FJsonObject>();
			Reviewer->SetStringField(TEXT("userId"), UserId);
			Reviewer->SetStringField(TEXT("type"), TEXT("REVIEWER_TYPE_OPTIONAL"));
			Reviewers.Add(MakeShared<FJsonValueObject>(Reviewer));
		}
		Request->SetArrayField(TEXT("reviewers"), Reviewers);
	}
	return Request;
}

TSharedRef<FJsonObject> FCrowdReviewService::BuildEditRequest(const FString& InChangeRequestId, const FString& InTitle, const FString& InBody)
{
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("changeRequestId"), InChangeRequestId);
	Request->SetStringField(TEXT("title"), InTitle);
	if (!InBody.IsEmpty())
	{
		Request->SetStringField(TEXT("description"), InBody);
	}
	return Request;
}

TSharedRef<FJsonObject> FCrowdReviewService::BuildSetReviewerRequest(const FString& InChangeRequestId, const FString& InUserId)
{
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("changeRequestId"), InChangeRequestId);
	Request->SetStringField(TEXT("userId"), InUserId);
	Request->SetStringField(TEXT("type"), TEXT("REVIEWER_TYPE_OPTIONAL"));
	return Request;
}

TSharedRef<FJsonObject> FCrowdReviewService::BuildFindUserRequest(const FString& InRepositoryId, const FString& InLogin)
{
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("repositoryId"), InRepositoryId);
	Request->SetStringField(TEXT("username"), InLogin);
	return Request;
}

bool FCrowdReviewService::ParseChangeRequest(const TSharedPtr<FJsonObject>& InObject, FCrowdChangeRequest& OutChangeRequest)
{
	if (!InObject.IsValid())
	{
		return false;
	}

	FCrowdChangeRequest ChangeRequest;
	const int64 Sequence = CrowdReviewServicePrivate::ParseSequence(InObject->TryGetField(TEXT("sequence")));
	if (!InObject->TryGetStringField(TEXT("id"), ChangeRequest.Id) || ChangeRequest.Id.IsEmpty() || Sequence <= 0 || Sequence > MAX_int32)
	{
		return false;
	}
	ChangeRequest.Sequence = static_cast<int32>(Sequence);

	FString State;
	InObject->TryGetStringField(TEXT("state"), State);
	ChangeRequest.State = CrowdReviewServicePrivate::ParseState(State);
	InObject->TryGetStringField(TEXT("title"), ChangeRequest.Title);
	InObject->TryGetStringField(TEXT("authorUserId"), ChangeRequest.AuthorUserId);

	const TSharedPtr<FJsonObject>* Branch = nullptr;
	if (InObject->TryGetObjectField(TEXT("compare"), Branch))
	{
		(*Branch)->TryGetStringField(TEXT("branchName"), ChangeRequest.CompareBranch);
		(*Branch)->TryGetStringField(TEXT("branchId"), ChangeRequest.CompareBranchId);
	}
	if (InObject->TryGetObjectField(TEXT("base"), Branch))
	{
		(*Branch)->TryGetStringField(TEXT("branchName"), ChangeRequest.BaseBranch);
		(*Branch)->TryGetStringField(TEXT("branchId"), ChangeRequest.BaseBranchId);
	}

	const TArray<TSharedPtr<FJsonValue>>* Reviewers = nullptr;
	if (InObject->TryGetArrayField(TEXT("reviewers"), Reviewers))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Reviewers)
		{
			const TSharedPtr<FJsonObject>* ReviewerObject = nullptr;
			FCrowdChangeRequest::FReviewer Reviewer;
			if (Value.IsValid() && Value->TryGetObject(ReviewerObject) && (*ReviewerObject)->TryGetStringField(TEXT("userId"), Reviewer.UserId))
			{
				FString Status;
				(*ReviewerObject)->TryGetStringField(TEXT("status"), Status);
				Reviewer.bApproved = Status.Equals(TEXT("REVIEWER_STATUS_APPROVED"));
				ChangeRequest.Reviewers.Add(MoveTemp(Reviewer));
			}
		}
	}

	OutChangeRequest = MoveTemp(ChangeRequest);
	return true;
}

bool FCrowdReviewService::ParseListResponse(const TSharedPtr<FJsonObject>& InResponse, TArray<FCrowdChangeRequest>& OutChangeRequests)
{
	OutChangeRequests.Reset();
	if (!InResponse.IsValid())
	{
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!InResponse->TryGetArrayField(TEXT("changeRequests"), Items))
	{
		return true;
	}

	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FCrowdChangeRequest ChangeRequest;
		if (Item.IsValid() && Item->TryGetObject(Object) && ParseChangeRequest(*Object, ChangeRequest))
		{
			OutChangeRequests.Add(MoveTemp(ChangeRequest));
		}
	}
	return true;
}

bool FCrowdReviewService::ReadExistingChangeRequest(const FLoreWebApiResult& InResult, FCrowdChangeRequest& OutChangeRequest)
{
	if (!InResult.HasCode(TEXT("already_exists")) || !InResult.Error.Reason.Equals(TEXT("CHANGE_REQUEST_EXISTS")))
	{
		return false;
	}

	const FString* Id = InResult.Error.Metadata.Find(TEXT("change_request_id"));
	const FString* SequenceText = InResult.Error.Metadata.Find(TEXT("sequence"));
	if (Id == nullptr || Id->IsEmpty() || SequenceText == nullptr || !SequenceText->IsNumeric())
	{
		return false;
	}
	const int64 Sequence = FCString::Atoi64(**SequenceText);
	if (Sequence <= 0 || Sequence > MAX_int32)
	{
		return false;
	}

	OutChangeRequest = FCrowdChangeRequest();
	OutChangeRequest.Id = *Id;
	OutChangeRequest.Sequence = static_cast<int32>(Sequence);
	OutChangeRequest.State = FCrowdChangeRequest::EState::Active;
	return true;
}

FString FCrowdReviewService::ParseFoundUserId(const TSharedPtr<FJsonObject>& InResponse, FString* OutDisplayName)
{
	const TArray<TSharedPtr<FJsonValue>>* Users = nullptr;
	if (!InResponse.IsValid() || !InResponse->TryGetArrayField(TEXT("users"), Users))
	{
		return FString();
	}
	for (const TSharedPtr<FJsonValue>& Value : *Users)
	{
		const TSharedPtr<FJsonObject>* User = nullptr;
		FString Id;
		if (Value.IsValid() && Value->TryGetObject(User) && (*User)->TryGetStringField(TEXT("id"), Id) && !Id.IsEmpty())
		{
			if (OutDisplayName != nullptr)
			{
				(*User)->TryGetStringField(TEXT("displayName"), *OutDisplayName);
			}
			return Id;
		}
	}
	return FString();
}

const FCrowdChangeRequest* FCrowdReviewService::FindActiveChangeRequest(const TArray<FCrowdChangeRequest>& InChangeRequests, const FString& InBaseBranchId, const FString& InCompareBranchId)
{
	const FCrowdChangeRequest* Best = nullptr;
	for (const FCrowdChangeRequest& ChangeRequest : InChangeRequests)
	{
		if (!ChangeRequest.IsActive()
			|| (!ChangeRequest.BaseBranchId.IsEmpty() && !ChangeRequest.BaseBranchId.Equals(InBaseBranchId, ESearchCase::IgnoreCase))
			|| (!ChangeRequest.CompareBranchId.IsEmpty() && !ChangeRequest.CompareBranchId.Equals(InCompareBranchId, ESearchCase::IgnoreCase)))
		{
			continue;
		}

		if (Best == nullptr || ChangeRequest.Sequence > Best->Sequence)
		{
			Best = &ChangeRequest;
		}
	}

	return Best;
}

bool FCrowdReviewService::IsUserId(const FString& InValue)
{
	if (InValue.Len() != 32)
	{
		return false;
	}
	for (const TCHAR Char : InValue)
	{
		if (!FChar::IsHexDigit(Char))
		{
			return false;
		}
	}
	return true;
}

FString FCrowdReviewService::NormalizeReviewer(const FString& InValue)
{
	return InValue.TrimStartAndEnd().TrimChar(TEXT('@'));
}

void FCrowdReviewService::SplitDescription(const FString& InDescription, FString& OutTitle, FString& OutBody)
{
	FString Normalized = InDescription.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\r"), TEXT("\n"));
	Normalized.TrimStartAndEndInline();

	FString Rest;
	if (!Normalized.Split(TEXT("\n"), &OutTitle, &Rest))
	{
		OutTitle = Normalized;
		Rest.Reset();
	}

	OutTitle.TrimStartAndEndInline();
	OutBody = Rest.TrimStartAndEnd();

	if (FTCHARToUTF8(*OutTitle).Length() > MaxTitleBytes)
	{
		const int32 TitleLength = OutTitle.Len();
		OutTitle = TruncateToUtf8Bytes(OutTitle, MaxTitleBytes - FTCHARToUTF8(TruncationEllipsis).Length()) + TruncationEllipsis;
		UE_LOGF(LogSubmitTool, Warning, "Lore: the change request title is %d characters long and is cut to %d UTF-8 bytes.", TitleLength, MaxTitleBytes);
	}

	const int32 BodyBytes = FTCHARToUTF8(*OutBody).Length();
	if (BodyBytes > MaxDescriptionBytes)
	{
		UE_LOGF(LogSubmitTool, Warning, "Lore: the change request description is %d UTF-8 bytes long and is cut to %d.", BodyBytes, MaxDescriptionBytes);
		OutBody = TruncateWithMarker(OutBody, MaxDescriptionBytes);
	}
}

FString FCrowdReviewService::TruncateToUtf8Bytes(const FString& InValue, int32 InMaxBytes)
{
	int32 Bytes = 0;
	int32 Length = 0;
	while (Length < InValue.Len())
	{
		const int32 CharLength = StringConv::IsHighSurrogate(InValue[Length]) && Length + 1 < InValue.Len() ? 2 : 1;
		const int32 CharBytes = FTCHARToUTF8(*InValue.Mid(Length, CharLength)).Length();
		if (Bytes + CharBytes > InMaxBytes)
		{
			break;
		}
		Bytes += CharBytes;
		Length += CharLength;
	}
	return InValue.Left(Length);
}

FString FCrowdReviewService::TruncateWithMarker(const FString& InBody, int32 InMaxBytes)
{
	const FString Marker = FString::Printf(TEXT("\n\n%s"), TruncationMarker);
	return TruncateToUtf8Bytes(InBody, FMath::Max(0, InMaxBytes - FTCHARToUTF8(*Marker).Length())) + Marker;
}

FString FCrowdReviewService::EncodeUrlComponent(const FString& InValue)
{
	// RFC 3986 unreserved characters stay; everything else is percent-encoded from UTF-8.
	const FTCHARToUTF8 Utf8(*InValue);
	TStringBuilder<256> Builder;
	for (int32 Index = 0; Index < Utf8.Length(); ++Index)
	{
		const uint8 Char = static_cast<uint8>(Utf8.Get()[Index]);
		if ((Char >= 'A' && Char <= 'Z') || (Char >= 'a' && Char <= 'z') || (Char >= '0' && Char <= '9')
			|| Char == '-' || Char == '.' || Char == '_' || Char == '~')
		{
			Builder.AppendChar(static_cast<TCHAR>(Char));
		}
		else
		{
			Builder.Appendf(TEXT("%%%02X"), Char);
		}
	}

	return Builder.ToString();
}

FString FCrowdReviewService::GetBaseBranch() const
{
	return FLoreOfficialBranchResolver::SelectReviewBase(Parameters.ReviewBaseBranch, ParentBranchSource ? ParentBranchSource() : FString());
}

FString FCrowdReviewService::CurrentBranch() const
{
	const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	const TSharedPtr<ISTSourceControlService> SourceControlService = Provider.IsValid() ? Provider->GetService<ISTSourceControlService>() : nullptr;
	return SourceControlService.IsValid() ? SourceControlService->GetCurrentStreamName() : FString();
}

FString FCrowdReviewService::CurrentDescription() const
{
	const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	const TSharedPtr<IChangelistService> ChangelistService = Provider.IsValid() ? Provider->GetService<IChangelistService>() : nullptr;
	return ChangelistService.IsValid() ? ChangelistService->GetCLDescription() : FString();
}

void FCrowdReviewService::ResolveAccess(uint32 InGeneration, const TArray<FString>& InBranchNames, TFunction<void(const FLoreWebApiAccess&)> InOnComplete)
{
	if (!AccessResolver)
	{
		FLoreWebApiAccess Access;
		Access.Error = TEXT("no access resolver");
		InOnComplete(Access);
		return;
	}
	AccessResolver(InBranchNames, [this, Alive = TWeakPtr<bool>(AliveToken), InGeneration, OnComplete = MoveTemp(InOnComplete)](const FLoreWebApiAccess& InAccess)
	{
		if (!Alive.IsValid() || !IsCurrent(InGeneration))
		{
			return;
		}
		if (InAccess.IsValid())
		{
			Client.SetToken(InAccess.Token);
		}
		OnComplete(InAccess);
	});
}

void FCrowdReviewService::Call(uint32 InGeneration, const TCHAR* InMethod, const TSharedRef<FJsonObject>& InBody, FOnLoreWebApiResult InOnComplete)
{
	// The client outlives no service, so a live client answer means this is alive too.
	Client.Call(InMethod, InBody, [this, InGeneration, OnComplete = MoveTemp(InOnComplete)](const FLoreWebApiResult& InResult)
	{
		if (IsCurrent(InGeneration))
		{
			OnComplete(InResult);
		}
	});
}

void FCrowdReviewService::ListActive(uint32 InGeneration, const FString& InBaseBranchId, const FString& InCompareBranchId, FOnChangeRequestsListed InOnComplete)
{
	Call(InGeneration, FLoreWebApiClient::ListChangeRequests, BuildListRequest(Parameters.RepositoryId, InBaseBranchId, InCompareBranchId), [InBaseBranchId, InCompareBranchId, OnComplete = MoveTemp(InOnComplete)](const FLoreWebApiResult& InResult)
	{
		TArray<FCrowdChangeRequest> Listed;
		if (!InResult.IsSuccess() || !ParseListResponse(InResult.Json, Listed))
		{
			OnComplete(InResult, false, MoveTemp(Listed));
			return;
		}

		// The server filters by the pair; checked again so an ignored filter cannot reuse another branch's.
		TArray<FCrowdChangeRequest> Active;
		if (const FCrowdChangeRequest* Found = FindActiveChangeRequest(Listed, InBaseBranchId, InCompareBranchId))
		{
			Active.Add(*Found);
		}
		OnComplete(InResult, true, MoveTemp(Active));
	});
}

void FCrowdReviewService::CancelFetch(const FString& InReason)
{
	const OnGetReviewComplete Callback = PendingFetchComplete;
	PendingFetchComplete.Unbind();
	bFetchInFlight = false;
	bReviewFetchCompleted = true;
	BeginOperation();
	Client.CancelAll();
	Callback.ExecuteIfBound(Review, InReason);
}

void FCrowdReviewService::SetReview(const FCrowdChangeRequest& InChangeRequest, const FString& InCompareBranch)
{
	Review = MakeUnique<FSwarmReview>();
	Review->Id = InChangeRequest.Sequence;
	Review->State = InChangeRequest.GetStateName();
	ReviewChangeRequestId = InChangeRequest.Id;
	ReviewBranch = InCompareBranch;

	// Keyed by login like Swarm participants, so approvals fill #rb; reviewers without a known login are left out.
	const FString AuthorLogin = UserDirectory.IsValid() ? UserDirectory->FindKnownLogin(InChangeRequest.AuthorUserId) : FString();
	Review->Author = AuthorLogin.IsEmpty() ? InChangeRequest.AuthorUserId : AuthorLogin;
	for (const FCrowdChangeRequest::FReviewer& Reviewer : InChangeRequest.Reviewers)
	{
		const FString Login = UserDirectory.IsValid() ? UserDirectory->FindKnownLogin(Reviewer.UserId) : FString();
		if (!Login.IsEmpty())
		{
			FSwarmReviewParticipant& Participant = Review->Participants.Add(Login);
			Participant.Vote.Value = Reviewer.bApproved ? 1 : 0;
			Participant.Vote.Version = 0;
			Participant.Vote.IsStale = false;
		}
	}
}
