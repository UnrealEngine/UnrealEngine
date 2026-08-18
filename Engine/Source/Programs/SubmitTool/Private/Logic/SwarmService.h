// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Models/SwarmReview.h"
#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"

#include "HttpModule.h"

class FSubmitToolServiceProvider;

DECLARE_DELEGATE_TwoParams(OnGetReviewComplete, const TUniquePtr<FSwarmReview>&, const FString&)
DECLARE_DELEGATE_TwoParams(OnCreateReviewComplete, bool, const FString&)

class FSwarmService : public ISubmitToolService
{
public:
	FSwarmService(TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	void FetchReview(const OnGetReviewComplete& OnComplete);

	void CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete);

	void UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription);


	const TUniquePtr<FSwarmReview>& GetReview() const { return Review; }

	// True once we've heard back from Swarm and nothing is in flight, so callers can tell "this CL has no review" apart from "we haven't looked yet".
	bool IsReviewStateKnown() const { return bReviewFetchCompleted && !IsReviewFetchInFlight(); }

	bool IsReviewFetchInFlight() const { return FetchSwarmRequest.IsValid() && FetchSwarmRequest->GetStatus() == EHttpRequestStatus::Processing; }

	bool GetCurrentReviewUrl(FString& OutUrl) const
	{
		if(Review.IsValid())
		{
			OutUrl = BuildReviewURL(FString::FromInt(Review->Id));
		}

		return Review.IsValid();
	}

	FString BuildReviewURL(const FString& InReviewId) const
	{
		return FString::Printf(TEXT("%s/reviews/%s"), *SwarmURL, *InReviewId);
	}

	void CancelOperations()
	{
		if(FetchSwarmRequest.IsValid())
		{
			FetchSwarmRequest->CancelRequest();
		}

		if(CreateSwarmRequest.IsValid())
		{
			CreateSwarmRequest->CancelRequest();
		}

		if(UpdateSwarmRequest.IsValid())
		{
			UpdateSwarmRequest->CancelRequest();
		}
	}

	bool IsRequestRunning() const
	{
		return (CreateSwarmRequest.IsValid() && CreateSwarmRequest->GetStatus() == EHttpRequestStatus::Processing)
			|| (UpdateSwarmRequest.IsValid() && UpdateSwarmRequest->GetStatus() == EHttpRequestStatus::Processing);
	}

	const TArray<FString> GetUsersInSwarmTag() const;

private:
	FString ReviewsURL();

private:
	TSharedPtr<IHttpRequest> FetchSwarmRequest;
	TSharedPtr<IHttpRequest> CreateSwarmRequest;
	TSharedPtr<IHttpRequest> UpdateSwarmRequest;

	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
	UE::Tasks::TTask<TSharedRef<FSCCommand>> GetSwarmURLTask;
	FString SwarmURL;
	TUniquePtr<FSwarmReview> Review = nullptr;
	bool bReviewFetchCompleted = false;

	TArray<TSharedPtr<FUserData>>* Users = nullptr;
	TArray<TSharedPtr<FString>>* Groups = nullptr;
};

Expose_TNameOf(FSwarmService);
