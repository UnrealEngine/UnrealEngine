// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Models/SwarmReview.h"
#include "Logic/Services/Interfaces/IReviewService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"

#include "HttpModule.h"

class FSubmitToolServiceProvider;

class FSwarmService final : public IReviewService
{
public:
	FSwarmService(TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	virtual void FetchReview(const OnGetReviewComplete& OnComplete) override;

	virtual void CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete) override;

	virtual void UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription) override;


	virtual const TUniquePtr<FSwarmReview>& GetReview() const override { return Review; }

	// True once we've heard back from Swarm and nothing is in flight, so callers can tell "this CL has no review" apart from "we haven't looked yet".
	virtual bool IsReviewStateKnown() const override { return bReviewFetchCompleted && !IsReviewFetchInFlight(); }

	virtual bool IsReviewFetchInFlight() const override { return FetchSwarmRequest.IsValid() && FetchSwarmRequest->GetStatus() == EHttpRequestStatus::Processing; }

	virtual bool GetCurrentReviewUrl(FString& OutUrl) const override
	{
		if(Review.IsValid())
		{
			OutUrl = BuildReviewURL(FString::FromInt(Review->Id));
		}

		return Review.IsValid();
	}

	virtual FString BuildReviewURL(const FString& InReviewId) const override
	{
		return FString::Printf(TEXT("%s/reviews/%s"), *SwarmURL, *InReviewId);
	}

	virtual void CancelOperations() override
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

	virtual bool IsRequestRunning() const override
	{
		return (CreateSwarmRequest.IsValid() && CreateSwarmRequest->GetStatus() == EHttpRequestStatus::Processing)
			|| (UpdateSwarmRequest.IsValid() && UpdateSwarmRequest->GetStatus() == EHttpRequestStatus::Processing);
	}

	virtual const TArray<FString> GetUsersInSwarmTag() const override;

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

// No Expose_TNameOf: the service is registered and looked up as IReviewService only.
