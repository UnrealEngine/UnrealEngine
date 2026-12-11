// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineStoreInterfaceV2.h"
#include "OnlineSubsystem.h"

// Steps used only by Tests/StoreV2/StoreV2NullTests.cpp (Null-only cases).

/** What a StoreV2 query delegate delivered. Shared with the delegate so the delegate never captures the step. */
struct FStoreV2NullQueryResult
{
	int32 NumCalls = 0;
	bool bWasSuccessful = false;
	TArray<FUniqueOfferId> OfferIds;
	FString Error;
};

/**
 * Base for the StoreV2 query steps: issues the query once, waits (ContinueStepping) until the delegate has fired,
 * then ticks a few more times and checks the delegate fired exactly once.
 */
struct FStoreV2NullQueryStepBase : public FTestPipeline::FStep
{
	FStoreV2NullQueryStepBase(FUniqueNetIdPtr* InUserId, const TSharedRef<FStoreV2NullQueryResult>& InResult)
		: UserId(InUserId)
		, Result(InResult)
	{}

	virtual ~FStoreV2NullQueryStepBase() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Call:
		{
			IOnlineStoreV2Ptr StoreV2 = OnlineSubsystem->GetStoreV2Interface();
			REQUIRE(StoreV2 != nullptr);
			REQUIRE(UserId != nullptr);
			REQUIRE(UserId->IsValid());
			REQUIRE((*UserId)->IsValid());
			Issue(*StoreV2, **UserId);
			State = EState::Waiting;
			break;
		}
		case EState::Waiting:
		{
			if (Result->NumCalls > 0)
			{
				State = EState::Settling;
			}
			break;
		}
		case EState::Settling:
		{
			// Give a duplicate callback (queued for a later tick) the chance to arrive before counting.
			if (++SettleTicks >= NumSettleTicks)
			{
				CHECK(Result->NumCalls == 1);
				return EContinuance::Done;
			}
			break;
		}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	virtual void Issue(IOnlineStoreV2& StoreV2, const FUniqueNetId& InUserId) = 0;

	FOnQueryOnlineStoreOffersComplete MakeOffersDelegate() const
	{
		return FOnQueryOnlineStoreOffersComplete::CreateLambda([WeakResult = TWeakPtr<FStoreV2NullQueryResult>(Result)](bool bWasSuccessful, const TArray<FUniqueOfferId>& OfferIds, const FString& Error)
			{
				if (TSharedPtr<FStoreV2NullQueryResult> Pinned = WeakResult.Pin())
				{
					++Pinned->NumCalls;
					Pinned->bWasSuccessful = bWasSuccessful;
					Pinned->OfferIds = OfferIds;
					Pinned->Error = Error;
				}
			});
	}

	enum class EState { Call, Waiting, Settling } State = EState::Call;
	static constexpr int32 NumSettleTicks = 3;
	int32 SettleTicks = 0;
	FUniqueNetIdPtr* UserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> Result;
};

/** Calls IOnlineStoreV2::QueryCategories once and records the callback in Result (OfferIds stays empty). */
struct FStoreV2NullQueryCategoriesStep : public FStoreV2NullQueryStepBase
{
	using FStoreV2NullQueryStepBase::FStoreV2NullQueryStepBase;

protected:
	virtual void Issue(IOnlineStoreV2& StoreV2, const FUniqueNetId& InUserId) override
	{
		StoreV2.QueryCategories(InUserId, FOnQueryOnlineStoreCategoriesComplete::CreateLambda([WeakResult = TWeakPtr<FStoreV2NullQueryResult>(Result)](bool bWasSuccessful, const FString& Error)
			{
				if (TSharedPtr<FStoreV2NullQueryResult> Pinned = WeakResult.Pin())
				{
					++Pinned->NumCalls;
					Pinned->bWasSuccessful = bWasSuccessful;
					Pinned->Error = Error;
				}
			}));
	}
};

/** Calls IOnlineStoreV2::QueryOffersByFilter once with an empty filter and records the callback in Result. */
struct FStoreV2NullQueryOffersByFilterStep : public FStoreV2NullQueryStepBase
{
	using FStoreV2NullQueryStepBase::FStoreV2NullQueryStepBase;

protected:
	virtual void Issue(IOnlineStoreV2& StoreV2, const FUniqueNetId& InUserId) override
	{
		StoreV2.QueryOffersByFilter(InUserId, FOnlineStoreFilter(), MakeOffersDelegate());
	}
};

/** Calls IOnlineStoreV2::QueryOffersById once with OfferIds and records the callback in Result. */
struct FStoreV2NullQueryOffersByIdStep : public FStoreV2NullQueryStepBase
{
	FStoreV2NullQueryOffersByIdStep(FUniqueNetIdPtr* InUserId, const TArray<FUniqueOfferId>& InOfferIds, const TSharedRef<FStoreV2NullQueryResult>& InResult)
		: FStoreV2NullQueryStepBase(InUserId, InResult)
		, OfferIds(InOfferIds)
	{}

protected:
	virtual void Issue(IOnlineStoreV2& StoreV2, const FUniqueNetId& InUserId) override
	{
		StoreV2.QueryOffersById(InUserId, OfferIds, MakeOffersDelegate());
	}

	TArray<FUniqueOfferId> OfferIds;
};
