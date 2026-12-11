// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"
#include "OnlineSubsystemCatchHelper.h"

#include "Interfaces/OnlinePurchaseInterface.h"
#include "OnlineError.h"
#include "OnlineSubsystem.h"

// Null-only helpers for Tests/Purchase/PurchaseNullTests.cpp. Nothing here is used by the shared Purchase helpers.

/**
 * Calls IOnlinePurchase::Checkout (receipt overload) for *UserId, keeps stepping until the delegate fires, then checks
 * it fired exactly once and hands the result and a copy of the receipt to OnComplete.
 * The delegate only captures a shared call state, so it is safe if it fires after the step is gone.
 */
struct FPurchaseNullCheckoutStep : public FTestPipeline::FStep
{
	using FOnComplete = TFunction<void(const FOnlineError&, const FPurchaseReceipt&)>;

	FPurchaseNullCheckoutStep(FUniqueNetIdPtr* InUserId, const FPurchaseCheckoutRequest& InCheckoutRequest, FOnComplete&& InOnComplete)
		: UserId(InUserId)
		, CheckoutRequest(InCheckoutRequest)
		, OnComplete(MoveTemp(InOnComplete))
	{}

	virtual ~FPurchaseNullCheckoutStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Call:
		{
			IOnlinePurchasePtr OnlinePurchasePtr = OnlineSubsystem->GetPurchaseInterface();
			REQUIRE(OnlinePurchasePtr != nullptr);
			REQUIRE(UserId != nullptr);
			REQUIRE(UserId->IsValid());

			TSharedRef<FCallState> LocalCallState = CallState;
			OnlinePurchasePtr->Checkout(*UserId->Get(), CheckoutRequest, FOnPurchaseCheckoutComplete::CreateLambda(
				[LocalCallState](const FOnlineError& Result, const TSharedRef<FPurchaseReceipt>& Receipt)
				{
					++LocalCallState->NumCalls;
					LocalCallState->Result.Emplace(Result);
					LocalCallState->Receipt.Emplace(*Receipt);
				}));

			State = EState::Waiting;
			break;
		}
		case EState::Waiting:
		{
			if (CallState->NumCalls > 0)
			{
				// Give a duplicate call one more tick to show up before counting.
				State = EState::Settle;
			}
			break;
		}
		case EState::Settle:
		{
			CHECK(CallState->NumCalls == 1);
			REQUIRE(CallState->Result.IsSet());
			REQUIRE(CallState->Receipt.IsSet());
			OnComplete(CallState->Result.GetValue(), CallState->Receipt.GetValue());
			return EContinuance::Done;
		}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	struct FCallState
	{
		int32 NumCalls = 0;
		TOptional<FOnlineError> Result;
		TOptional<FPurchaseReceipt> Receipt;
	};

	enum class EState { Call, Waiting, Settle } State = EState::Call;

	FUniqueNetIdPtr* UserId = nullptr;
	FPurchaseCheckoutRequest CheckoutRequest;
	FOnComplete OnComplete;
	TSharedRef<FCallState> CallState = MakeShared<FCallState>();
};

/**
 * Calls IOnlinePurchase::QueryReceipts for *UserId, keeps stepping until the delegate fires, then checks it fired
 * exactly once and hands the result to OnComplete. Same delegate lifetime rule as FPurchaseNullCheckoutStep.
 */
struct FPurchaseNullQueryReceiptsStep : public FTestPipeline::FStep
{
	using FOnComplete = TFunction<void(const FOnlineError&)>;

	FPurchaseNullQueryReceiptsStep(FUniqueNetIdPtr* InUserId, bool bInRestoreReceipts, FOnComplete&& InOnComplete)
		: UserId(InUserId)
		, bRestoreReceipts(bInRestoreReceipts)
		, OnComplete(MoveTemp(InOnComplete))
	{}

	virtual ~FPurchaseNullQueryReceiptsStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Call:
		{
			IOnlinePurchasePtr OnlinePurchasePtr = OnlineSubsystem->GetPurchaseInterface();
			REQUIRE(OnlinePurchasePtr != nullptr);
			REQUIRE(UserId != nullptr);
			REQUIRE(UserId->IsValid());

			TSharedRef<FCallState> LocalCallState = CallState;
			OnlinePurchasePtr->QueryReceipts(*UserId->Get(), bRestoreReceipts, FOnQueryReceiptsComplete::CreateLambda(
				[LocalCallState](const FOnlineError& Result)
				{
					++LocalCallState->NumCalls;
					LocalCallState->Result.Emplace(Result);
				}));

			State = EState::Waiting;
			break;
		}
		case EState::Waiting:
		{
			if (CallState->NumCalls > 0)
			{
				State = EState::Settle;
			}
			break;
		}
		case EState::Settle:
		{
			CHECK(CallState->NumCalls == 1);
			REQUIRE(CallState->Result.IsSet());
			OnComplete(CallState->Result.GetValue());
			return EContinuance::Done;
		}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	struct FCallState
	{
		int32 NumCalls = 0;
		TOptional<FOnlineError> Result;
	};

	enum class EState { Call, Waiting, Settle } State = EState::Call;

	FUniqueNetIdPtr* UserId = nullptr;
	bool bRestoreReceipts = false;
	FOnComplete OnComplete;
	TSharedRef<FCallState> CallState = MakeShared<FCallState>();
};

namespace PurchaseNullTestHelpers
{
	/** Offer id and title of the fake offer FOnlineStoreV2Null creates in its constructor. */
	inline const TCHAR* KnownOfferId() { return TEXT("Item1_Id"); }
	inline const TCHAR* KnownOfferTitle() { return TEXT("Cool Item1"); }

	inline FPurchaseCheckoutRequest MakeCheckoutRequest(const FString& OfferId)
	{
		FPurchaseCheckoutRequest Request;
		Request.AddPurchaseOffer(FOfferNamespace(), OfferId, 1, true);
		return Request;
	}

	/** Checks Receipt holds exactly one offer entry matching OfferId and Quantity, with one line item named ItemName. */
	inline void CheckReceiptMatches(const FPurchaseReceipt& Receipt, const FString& OfferId, int32 Quantity, const FString& ItemName)
	{
		REQUIRE(Receipt.ReceiptOffers.Num() == 1);
		const FPurchaseReceipt::FReceiptOfferEntry& Entry = Receipt.ReceiptOffers[0];
		CHECK(Entry.Namespace.IsEmpty());
		CHECK(Entry.OfferId == OfferId);
		CHECK(Entry.Quantity == Quantity);
		REQUIRE(Entry.LineItems.Num() == 1);
		CHECK(Entry.LineItems[0].UniqueId == OfferId);
		CHECK(Entry.LineItems[0].ItemName == ItemName);
	}

	/** Checks two receipt lists hold the same receipts in the same order. */
	inline void CheckSameReceipts(const TArray<FPurchaseReceipt>& Actual, const TArray<FPurchaseReceipt>& Expected)
	{
		REQUIRE(Actual.Num() == Expected.Num());
		for (int32 Index = 0; Index < Actual.Num(); ++Index)
		{
			CHECK(Actual[Index].TransactionId == Expected[Index].TransactionId);
			CHECK(Actual[Index].TransactionState == Expected[Index].TransactionState);
			REQUIRE(Actual[Index].ReceiptOffers.Num() == Expected[Index].ReceiptOffers.Num());
			for (int32 OfferIndex = 0; OfferIndex < Actual[Index].ReceiptOffers.Num(); ++OfferIndex)
			{
				CHECK(Actual[Index].ReceiptOffers[OfferIndex].OfferId == Expected[Index].ReceiptOffers[OfferIndex].OfferId);
				CHECK(Actual[Index].ReceiptOffers[OfferIndex].Quantity == Expected[Index].ReceiptOffers[OfferIndex].Quantity);
			}
		}
	}
}
