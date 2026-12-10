// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Models/SwarmReview.h"

DECLARE_DELEGATE_TwoParams(OnGetReviewComplete, const TUniquePtr<FSwarmReview>&, const FString&)
DECLARE_DELEGATE_TwoParams(OnCreateReviewComplete, bool, const FString&)

// What the last create/update attempt produced, for the headless result event. A provider that has
// not attempted anything leaves bAttempted false and the event carries no review object.
struct FReviewOutcome
{
	bool bAttempted = false;
	bool bSucceeded = false;
	// The review was found already open for this change and reused instead of created.
	bool bReused = false;
	FString Id;
	// The backend's own id when it differs from Id (a change request's id on Lore); empty otherwise.
	FString BackendId;
	FString Url;
	// Where a person can create the review by hand when the automated path failed.
	FString FallbackCreateUrl;
	FString ErrorMessage;
};

// Code review backend for the current change. The review is modelled by FSwarmReview for both
// backends: Id is the backend's numeric review id (a change request's sequence number on Lore).
// Registered with the service provider under this interface only, so callers never cast to a
// concrete backend.
class IReviewService : public ISubmitToolService
{
public:
	virtual void FetchReview(const OnGetReviewComplete& OnComplete) = 0;
	virtual void CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete) = 0;
	// CreateReview for a change just pushed on InBranch with InDescription; with bInUpdateExisting a review
	// already open for the branch takes InDescription too. Backends whose review is not tied to a branch
	// ignore all three and create the review as CreateReview does.
	virtual void CreateReviewForBranch(const FString& InBranch, const FString& InDescription, bool bInUpdateExisting, const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete)
	{
		CreateReview(InReviewers, OnComplete);
	}
	virtual void UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription) = 0;

	virtual const TUniquePtr<FSwarmReview>& GetReview() const = 0;

	// True once the backend has answered and nothing is in flight, so callers can tell "this change has
	// no review" apart from "we haven't looked yet".
	virtual bool IsReviewStateKnown() const = 0;
	virtual bool IsReviewFetchInFlight() const = 0;

	virtual bool GetCurrentReviewUrl(FString& OutUrl) const = 0;
	// GetCurrentReviewUrl, and the id edits address, when the current review was found or made for InBranch.
	// Backends whose review is not tied to a branch have none.
	virtual bool GetReviewForBranch(const FString& InBranch, FString& OutUrl, FString& OutBackendId) const { return false; }
	virtual FString BuildReviewURL(const FString& InReviewId) const = 0;

	virtual void CancelOperations() = 0;
	virtual bool IsRequestRunning() const = 0;

	// Reviewer names taken from the change description tags.
	virtual const TArray<FString> GetUsersInSwarmTag() const = 0;

	virtual FReviewOutcome GetLastOutcome() const { return FReviewOutcome(); }
};

Expose_TNameOf(IReviewService);
