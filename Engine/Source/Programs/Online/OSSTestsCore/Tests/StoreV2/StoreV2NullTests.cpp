// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Null-only StoreV2 cases. They assert the fake offers FOnlineStoreV2Null creates, so they are tagged [.Null]
// (registered only for Null when the run's service list names it) and each body also skips on any other subsystem.

#include "TestDriver.h"
#include "TestUtilities.h"
#include "OnlineSubsystemCatchHelper.h"
#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/StoreV2/StoreV2NullHelper.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

#define STOREV2_TAG "[suite_storev2]"
#define EG_STOREV2_NULL_TAG STOREV2_TAG "[storev2null][.Null]"

#define STOREV2_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, STOREV2_TAG __VA_ARGS__)

namespace StoreV2NullTestsPrivate
{
	struct FFakeOffer
	{
		const TCHAR* Id;
		const TCHAR* Title;
		int64 Price;
	};

	// The offers FOnlineStoreV2Null's constructor creates (CreateFakeOffer), all priced in USD.
	const FFakeOffer FakeOffers[] =
	{
		{ TEXT("Item1_Id"), TEXT("Cool Item1"), 3 },
		{ TEXT("Item2_Id"), TEXT("Nice Item2"), 40 },
		{ TEXT("Item3_Id"), TEXT("Fab Item3"), 500 },
		{ TEXT("Item4_Id"), TEXT("$$$ Item4"), 6000 },
		{ TEXT("Item5_Id"), TEXT("Fake Item5"), 70000 },
	};

	constexpr int32 NumFakeOffers = UE_ARRAY_COUNT(FakeOffers);

	const TCHAR* const UnknownOfferId = TEXT("StoreV2NullTests_Unknown_Id");

	TArray<FUniqueOfferId> SortedFakeOfferIds()
	{
		TArray<FUniqueOfferId> Ids;
		for (const FFakeOffer& Fake : FakeOffers)
		{
			Ids.Add(Fake.Id);
		}
		Ids.Sort();
		return Ids;
	}

	TArray<FUniqueOfferId> Sorted(TArray<FUniqueOfferId> Ids)
	{
		Ids.Sort();
		return Ids;
	}

	void CheckOfferMatches(const FOnlineStoreOffer& Offer, const FFakeOffer& Fake)
	{
		CHECK(Offer.OfferId == FString(Fake.Id));
		CHECK(Offer.Title.ToString() == FString(Fake.Title));
		CHECK(Offer.NumericPrice == Fake.Price);
		CHECK(Offer.RegularPrice == Fake.Price);
		CHECK(Offer.CurrencyCode == TEXT("USD"));
	}
}

STOREV2_TEST_CASE("Null StoreV2: QueryCategories completes once and GetCategories returns no categories", EG_STOREV2_NULL_TAG "[querycategories]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> CategoriesResult = MakeShared<FStoreV2NullQueryResult>();
	TSharedRef<FStoreV2NullQueryResult> ControlResult = MakeShared<FStoreV2NullQueryResult>();

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryCategoriesStep>(&LocalUserId, CategoriesResult)
		// Positive control: the same user and store answer an offers query successfully.
		.EmplaceStep<FStoreV2NullQueryOffersByFilterStep>(&LocalUserId, ControlResult)
		.EmplaceLambda([CategoriesResult, ControlResult](IOnlineSubsystem* OnlineSubsystem)
			{
				// Pins current FOnlineStoreV2Null::QueryCategories behaviour: fails as not implemented and GetCategories returns none (UE-421738).
				CHECK(CategoriesResult->NumCalls == 1);
				CHECK(CategoriesResult->bWasSuccessful == false);
				CHECK(CategoriesResult->Error == TEXT("FOnlineStoreV2Null::QueryCategories Not Implemented"));

				IOnlineStoreV2Ptr StoreV2 = OnlineSubsystem->GetStoreV2Interface();
				REQUIRE(StoreV2 != nullptr);
				TArray<FOnlineStoreCategory> Categories;
				Categories.Emplace();
				StoreV2->GetCategories(Categories);
				CHECK(Categories.Num() == 0);

				CHECK(ControlResult->NumCalls == 1);
				CHECK(ControlResult->bWasSuccessful == true);
				CHECK(Sorted(ControlResult->OfferIds) == SortedFakeOfferIds());
			});

	RunToCompletion();
}

STOREV2_TEST_CASE("Null StoreV2: QueryOffersByFilter completes once with the fake offer ids", EG_STOREV2_NULL_TAG "[queryoffersbyfilter]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> Result = MakeShared<FStoreV2NullQueryResult>();

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryOffersByFilterStep>(&LocalUserId, Result)
		.EmplaceLambda([Result](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(Result->NumCalls == 1);
				CHECK(Result->bWasSuccessful == true);
				CHECK(Result->Error.IsEmpty());
				CHECK(Result->OfferIds.Num() == NumFakeOffers);
				CHECK(Sorted(Result->OfferIds) == SortedFakeOfferIds());
			});

	RunToCompletion();
}

STOREV2_TEST_CASE("Null StoreV2: GetOffers after QueryOffersByFilter returns the fake offers with ids, titles and prices", EG_STOREV2_NULL_TAG "[getoffers]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> Result = MakeShared<FStoreV2NullQueryResult>();

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryOffersByFilterStep>(&LocalUserId, Result)
		.EmplaceLambda([Result](IOnlineSubsystem* OnlineSubsystem)
			{
				REQUIRE(Result->NumCalls == 1);
				REQUIRE(Result->bWasSuccessful == true);

				IOnlineStoreV2Ptr StoreV2 = OnlineSubsystem->GetStoreV2Interface();
				REQUIRE(StoreV2 != nullptr);
				TArray<FOnlineStoreOfferRef> Offers;
				StoreV2->GetOffers(Offers);
				REQUIRE(Offers.Num() == NumFakeOffers);

				for (const FFakeOffer& Fake : FakeOffers)
				{
					const FOnlineStoreOfferRef* Found = Offers.FindByPredicate([&Fake](const FOnlineStoreOfferRef& Offer) { return Offer->OfferId == Fake.Id; });
					REQUIRE(Found != nullptr);
					CheckOfferMatches(**Found, Fake);
				}
			});

	RunToCompletion();
}

STOREV2_TEST_CASE("Null StoreV2: QueryOffersById for one known id completes once and includes that id", EG_STOREV2_NULL_TAG "[queryoffersbyid]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> Result = MakeShared<FStoreV2NullQueryResult>();
	const FUniqueOfferId KnownId = FakeOffers[2].Id;

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryOffersByIdStep>(&LocalUserId, TArray<FUniqueOfferId>{ KnownId }, Result)
		.EmplaceLambda([Result, KnownId](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(Result->NumCalls == 1);
				CHECK(Result->bWasSuccessful == true);
				CHECK(Result->Error.IsEmpty());
				CHECK(Result->OfferIds.Contains(KnownId));
				// Pins current FOnlineStoreV2Null::QueryOffers behaviour: returns every fake offer, ignoring OfferIds (UE-421738).
				CHECK(Sorted(Result->OfferIds) == SortedFakeOfferIds());
			});

	RunToCompletion();
}

STOREV2_TEST_CASE("Null StoreV2: GetOffer returns a known offer and null for an unknown id", EG_STOREV2_NULL_TAG "[getoffer]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> Result = MakeShared<FStoreV2NullQueryResult>();

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryOffersByFilterStep>(&LocalUserId, Result)
		.EmplaceLambda([Result](IOnlineSubsystem* OnlineSubsystem)
			{
				REQUIRE(Result->NumCalls == 1);
				REQUIRE(Result->bWasSuccessful == true);

				IOnlineStoreV2Ptr StoreV2 = OnlineSubsystem->GetStoreV2Interface();
				REQUIRE(StoreV2 != nullptr);

				// Positive control: a known id resolves to its offer.
				const FFakeOffer& Fake = FakeOffers[3];
				TSharedPtr<FOnlineStoreOffer> Known = StoreV2->GetOffer(Fake.Id);
				REQUIRE(Known.IsValid());
				CheckOfferMatches(*Known, Fake);

				CHECK(!StoreV2->GetOffer(UnknownOfferId).IsValid());
			});

	RunToCompletion();
}

STOREV2_TEST_CASE("Null StoreV2: QueryOffersById with an unknown id (pinned), with a known-id control", EG_STOREV2_NULL_TAG "[queryoffersbyid]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> ControlResult = MakeShared<FStoreV2NullQueryResult>();
	TSharedRef<FStoreV2NullQueryResult> UnknownResult = MakeShared<FStoreV2NullQueryResult>();
	const FUniqueOfferId KnownId = FakeOffers[0].Id;

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryOffersByIdStep>(&LocalUserId, TArray<FUniqueOfferId>{ KnownId }, ControlResult)
		.EmplaceStep<FStoreV2NullQueryOffersByIdStep>(&LocalUserId, TArray<FUniqueOfferId>{ FUniqueOfferId(UnknownOfferId) }, UnknownResult)
		.EmplaceLambda([ControlResult, UnknownResult, KnownId](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: the same user and store answer a known-id query with that id.
				CHECK(ControlResult->NumCalls == 1);
				CHECK(ControlResult->bWasSuccessful == true);
				CHECK(ControlResult->OfferIds.Contains(KnownId));

				CHECK(UnknownResult->NumCalls == 1);
				CHECK(!UnknownResult->OfferIds.Contains(FUniqueOfferId(UnknownOfferId)));
				// Pins current FOnlineStoreV2Null::QueryOffers behaviour: returns every fake offer, ignoring OfferIds (UE-421738).
				CHECK(UnknownResult->bWasSuccessful == true);
				CHECK(UnknownResult->Error.IsEmpty());
				CHECK(Sorted(UnknownResult->OfferIds) == SortedFakeOfferIds());

				IOnlineStoreV2Ptr StoreV2 = OnlineSubsystem->GetStoreV2Interface();
				REQUIRE(StoreV2 != nullptr);
				CHECK(!StoreV2->GetOffer(UnknownOfferId).IsValid());
			});

	RunToCompletion();
}

STOREV2_TEST_CASE("Null StoreV2: QueryOffersById with no ids fails once, with a known-id control", EG_STOREV2_NULL_TAG "[queryoffersbyid]")
{
	using namespace StoreV2NullTestsPrivate;
	if (GetSubsystem() != TEXT("NULL")) { SKIP("Null-only: asserts FOnlineStoreV2Null fake offers"); }

	FUniqueNetIdPtr LocalUserId = nullptr;
	TSharedRef<FStoreV2NullQueryResult> ControlResult = MakeShared<FStoreV2NullQueryResult>();
	TSharedRef<FStoreV2NullQueryResult> EmptyResult = MakeShared<FStoreV2NullQueryResult>();
	const FUniqueOfferId KnownId = FakeOffers[1].Id;

	GetLoginPipeline({ LocalUserId })
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(0, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FStoreV2NullQueryOffersByIdStep>(&LocalUserId, TArray<FUniqueOfferId>{ KnownId }, ControlResult)
		.EmplaceStep<FStoreV2NullQueryOffersByIdStep>(&LocalUserId, TArray<FUniqueOfferId>(), EmptyResult)
		.EmplaceLambda([ControlResult, EmptyResult, KnownId](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: the same user and store answer a known-id query with that id.
				CHECK(ControlResult->NumCalls == 1);
				CHECK(ControlResult->bWasSuccessful == true);
				CHECK(ControlResult->OfferIds.Contains(KnownId));

				CHECK(EmptyResult->NumCalls == 1);
				CHECK(EmptyResult->bWasSuccessful == false);
				CHECK(EmptyResult->OfferIds.Num() == 0);
				CHECK(EmptyResult->Error == TEXT("FOnlineStoreV2Null::No OfferIds requested"));
			});

	RunToCompletion();
}

#endif // PLATFORM_DESKTOP
