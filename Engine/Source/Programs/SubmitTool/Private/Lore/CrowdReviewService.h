// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logic/Services/Interfaces/IReviewService.h"
#include "Lore/LoreWebApi.h"
#include "Parameters/SubmitToolParameters.h"

class FJsonObject;
class FLoreUserDirectory;
class FSubmitToolServiceProvider;

// A change request as the Lore Web API describes it.
struct FCrowdChangeRequest
{
	enum class EState : uint8
	{
		// Known to be active without its exact state, as in an AlreadyExists error.
		Active,
		Draft,
		Open,
		Merging,
		Merged,
		Closed,
	};

	struct FReviewer
	{
		FString UserId;
		bool bApproved = false;
	};

	FString Id;
	int32 Sequence = 0;
	EState State = EState::Active;
	FString BaseBranch;
	FString BaseBranchId;
	FString CompareBranch;
	FString CompareBranchId;
	FString Title;
	FString AuthorUserId;
	TArray<FReviewer> Reviewers;

	// The service refuses a second change request for a branch pair while one is draft, open or merging.
	bool IsActive() const { return State != EState::Merged && State != EState::Closed; }
	FString GetStateName() const;
	bool HasReviewer(const FString& InUserId) const;
};

// Change request backend for a Lore workspace, over the Lore Web API ([SubmitTool.Lore] WebApiUrl).
// Authenticates with the repository access token Lore keeps for the workspace.
class FCrowdReviewService final : public IReviewService
{
public:
	// Requests use the workspace given with -root-dir for the token and branch ids.
	FCrowdReviewService(const FLoreParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	FCrowdReviewService(const FLoreParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider, TSharedRef<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver);
	~FCrowdReviewService();

	virtual void FetchReview(const OnGetReviewComplete& OnComplete) override;
	virtual void CreateReview(const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete) override;
	// The compare branch is InBranch, the branch the submit pushed.
	virtual void CreateReviewForBranch(const FString& InBranch, const FString& InDescription, bool bInUpdateExisting, const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete) override
	{
		CreateReviewFor(InBranch, InDescription, InReviewers, OnComplete, bInUpdateExisting);
	}
	virtual void UpdateReviewDescription(const TDelegate<void(bool)>& OnComplete, const FString& InDescription) override;

	virtual const TUniquePtr<FSwarmReview>& GetReview() const override { return Review; }
	virtual bool IsReviewStateKnown() const override { return bReviewFetchCompleted && !bFetchInFlight; }
	virtual bool IsReviewFetchInFlight() const override { return bFetchInFlight; }

	virtual bool GetCurrentReviewUrl(FString& OutUrl) const override;
	virtual bool GetReviewForBranch(const FString& InBranch, FString& OutUrl, FString& OutBackendId) const override;
	virtual FString BuildReviewURL(const FString& InReviewId) const override;

	// Drops the requests in flight. A creation or description update in flight completes as failed.
	virtual void CancelOperations() override;
	// Create and update only, as for Swarm: a lookup must not hold the model in a blocking state.
	virtual bool IsRequestRunning() const override { return bWriteInFlight; }

	// Values of the tags whose InputSubType is Swarm (#review), as the Swarm backend reads them.
	virtual const TArray<FString> GetUsersInSwarmTag() const override;

	virtual FReviewOutcome GetLastOutcome() const override { return LastOutcome; }

	// Page where a person can open the change request by hand, from ReviewCreateUrlTemplate.
	// Branch names are percent-encoded: they contain '/', which would otherwise split the path.
	FString BuildCreateReviewURL(const FString& InBaseBranch, const FString& InCompareBranch) const;

	// CreateReview / FetchReview with the compare branch and description given instead of read from
	// the source control and changelist services. A reused change request takes the title and body of
	// InDescription with bInUpdateExisting or bUpdateReviewOnResubmit; with bInUpdateExisting a failed update fails the call.
	void CreateReviewFor(const FString& InCompareBranch, const FString& InDescription, const TArray<FString>& InReviewers, const OnCreateReviewComplete& OnComplete, bool bInUpdateExisting = false);
	void FetchReviewFor(const FString& InCompareBranch, const OnGetReviewComplete& OnComplete);

	// Active change requests of one branch pair; the server filters, so one small page is enough.
	static TSharedRef<FJsonObject> BuildListRequest(const FString& InRepositoryId, const FString& InBaseBranchId, const FString& InCompareBranchId);
	static TSharedRef<FJsonObject> BuildCreateRequest(const FString& InRepositoryId, const FString& InBaseBranchId, const FString& InCompareBranchId, const FString& InTitle, const FString& InBody, const TArray<FString>& InReviewerIds);
	static TSharedRef<FJsonObject> BuildEditRequest(const FString& InChangeRequestId, const FString& InTitle, const FString& InBody);
	static TSharedRef<FJsonObject> BuildSetReviewerRequest(const FString& InChangeRequestId, const FString& InUserId);
	static TSharedRef<FJsonObject> BuildFindUserRequest(const FString& InRepositoryId, const FString& InLogin);

	static bool ParseChangeRequest(const TSharedPtr<FJsonObject>& InObject, FCrowdChangeRequest& OutChangeRequest);
	// {"changeRequests": [...]}; an absent list is an empty one (the server omits empty fields).
	static bool ParseListResponse(const TSharedPtr<FJsonObject>& InResponse, TArray<FCrowdChangeRequest>& OutChangeRequests);
	// The change request an AlreadyExists answer names (reason CHANGE_REQUEST_EXISTS); false when it names none.
	static bool ReadExistingChangeRequest(const FLoreWebApiResult& InResult, FCrowdChangeRequest& OutChangeRequest);
	// The user id of a FindUser answer; empty when nobody has that login.
	static FString ParseFoundUserId(const TSharedPtr<FJsonObject>& InResponse, FString* OutDisplayName = nullptr);
	static const FCrowdChangeRequest* FindActiveChangeRequest(const TArray<FCrowdChangeRequest>& InChangeRequests, const FString& InBaseBranchId, const FString& InCompareBranchId);
	// A Lore user id (32 hex digits), as opposed to a login.
	static bool IsUserId(const FString& InValue);
	// "@name" or "name" with the decoration removed; empty for an empty value.
	static FString NormalizeReviewer(const FString& InValue);

	// First line is the title, the remaining lines (leading blank lines dropped) the body.
	static void SplitDescription(const FString& InDescription, FString& OutTitle, FString& OutBody);
	static FString EncodeUrlComponent(const FString& InValue);

	// Server limits, in UTF-8 bytes.
	static constexpr int32 MaxTitleBytes = 1000;
	static constexpr int32 MaxDescriptionBytes = 262144;
	static constexpr int32 ListPageSize = 20;
	// Reviewers beyond this many are not looked up or assigned.
	static constexpr int32 MaxReviewers = 50;
	// The most requests one change request creation makes: access, list, a lookup per reviewer, create,
	// a list after an AlreadyExists without the id, the edit of a reused one when bUpdateReviewOnResubmit
	// is set, and a reviewer assignment per reviewer on a reused one.
	static constexpr int32 GetMaxRequestsPerCreate(bool bInUpdateOnReuse, int32 InReviewers)
	{
		return 4 + (bInUpdateOnReuse ? 1 : 0) + 2 * FMath::Min(InReviewers, MaxReviewers);
	}
	inline static const TCHAR* TruncationEllipsis = TEXT("...");
	inline static const TCHAR* TruncationMarker = TEXT("[Description truncated by SubmitTool; the commit message holds the full text.]");

	static FString TruncateToUtf8Bytes(const FString& InValue, int32 InMaxBytes);
	// InBody cut to at most InMaxBytes UTF-8 bytes including the truncation marker.
	static FString TruncateWithMarker(const FString& InBody, int32 InMaxBytes);

	// Supplies the current branch's immediate parent, the base when [SubmitTool.Lore] ReviewBaseBranch is
	// empty. Read at each request: the chain is read after the service is created.
	void SetParentBranchSource(TFunction<FString()> InSource) { ParentBranchSource = MoveTemp(InSource); }
	// Maps reviewer ids to logins for the review's participants (#rb). Without one there are none.
	void SetUserDirectory(TSharedPtr<FLoreUserDirectory> InUserDirectory) { UserDirectory = MoveTemp(InUserDirectory); }
	// The branch change requests target: ReviewBaseBranch, else the parent branch, else empty.
	FString GetBaseBranch() const;

	// Transport and token lookup of the services constructed from now on without one; null restores
	// HTTP and the LoreCore lookup. Lets tests drive a whole model without a server.
	static void SetTransportOverride(TSharedPtr<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver);

private:
	FString CurrentBranch() const;
	FString CurrentDescription() const;

	// Each operation gets a generation; answers for an older one (cancelled or superseded) are dropped.
	uint32 BeginOperation() { return ++Generation; }
	bool IsCurrent(uint32 InGeneration) const { return InGeneration == Generation; }

	// The token and the ids of InBranchNames; OnComplete runs only while InGeneration is current.
	void ResolveAccess(uint32 InGeneration, const TArray<FString>& InBranchNames, TFunction<void(const FLoreWebApiAccess&)> InOnComplete);
	void Call(uint32 InGeneration, const TCHAR* InMethod, const TSharedRef<FJsonObject>& InBody, FOnLoreWebApiResult InOnComplete);

	using FOnChangeRequestsListed = TFunction<void(const FLoreWebApiResult& InResult, bool bInListed, TArray<FCrowdChangeRequest>&& InChangeRequests)>;
	void ListActive(uint32 InGeneration, const FString& InBaseBranchId, const FString& InCompareBranchId, FOnChangeRequestsListed InOnComplete);
	void CancelFetch(const FString& InReason);

	// Context of one creation, carried from step to step.
	struct FCreateRequest
	{
		uint32 Generation = 0;
		FString CompareBranch;
		FString BaseBranch;
		FString CompareBranchId;
		FString BaseBranchId;
		FString Title;
		FString Body;
		bool bUpdateExisting = false;
		// The caller asked for the update, so a failed edit fails the operation.
		bool bRequireUpdate = false;
		FString UserId;
		TArray<FString> Reviewers;
		TArray<FString> ReviewerIds;
		TArray<FString> Warnings;
		OnCreateReviewComplete OnComplete;
	};
	using FCreateRef = TSharedRef<FCreateRequest>;

	void ResolveReviewers(FCreateRef InCreate, int32 InIndex, TFunction<void()> InOnComplete);
	void CreateNew(FCreateRef InCreate);
	void ReuseAfterExistsError(FCreateRef InCreate, const FLoreWebApiResult& InResult);
	void ReuseExisting(FCreateRef InCreate, const FCrowdChangeRequest& InChangeRequest);
	void AssignReviewers(FCreateRef InCreate, const FCrowdChangeRequest& InChangeRequest, int32 InIndex);
	void CompleteCreate(FCreateRef InCreate, const FCrowdChangeRequest& InChangeRequest, bool bInReused);
	void FailCreate(const FString& InError, const OnCreateReviewComplete& OnComplete);

	void SetReview(const FCrowdChangeRequest& InChangeRequest, const FString& InCompareBranch);

	const FLoreParameters& Parameters;
	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
	FLoreWebApiClient Client;
	FLoreWebApiAccessResolver AccessResolver;
	TUniquePtr<FSwarmReview> Review;
	// Id of Review's change request: edits address it, not the sequence.
	FString ReviewChangeRequestId;
	// The compare branch Review was found or made for.
	FString ReviewBranch;
	OnGetReviewComplete PendingFetchComplete;
	// The delegates of the creation or description update in flight, answered by CancelOperations.
	OnCreateReviewComplete PendingCreateComplete;
	TDelegate<void(bool)> PendingUpdateComplete;
	uint32 Generation = 0;
	bool bReviewFetchCompleted = false;
	bool bFetchInFlight = false;
	bool bWriteInFlight = false;
	FReviewOutcome LastOutcome;
	TFunction<FString()> ParentBranchSource;
	TSharedPtr<FLoreUserDirectory> UserDirectory;
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);
};
