// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineCatchHelper.h"

// [AUTH] keeps these cases under the Auth suite's DisableTestTags; each case is additionally
// gated to Null below, because these expectations are only verified on Null (see each SKIP reason).
#define AUTH_LOCAL_USER_TAG "[AUTH]"
#define AUTH_LOCAL_USER_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, AUTH_LOCAL_USER_TAG __VA_ARGS__)

namespace AuthLocalUserTestsPrivate
{
	// A platform user id no test maps an input device to, so no local account can exist for it.
	const FPlatformUserId UnusedPlatformUserId = FPlatformUserId::CreateFromInternalId(999);

	bool ContainsAccount(const TArray<TSharedRef<FAccountInfo>>& AccountInfos, const FAccountId& AccountId)
	{
		return AccountInfos.ContainsByPredicate([&AccountId](const TSharedRef<FAccountInfo>& AccountInfo) { return AccountInfo->AccountId == AccountId; });
	}

	// Finds the listed entry by its PlatformUserId field, not the map key the by-platform-user lookup uses.
	const TSharedRef<FAccountInfo>* FindByPlatformUser(const TArray<TSharedRef<FAccountInfo>>& AccountInfos, FPlatformUserId PlatformUserId)
	{
		return AccountInfos.FindByPredicate([PlatformUserId](const TSharedRef<FAccountInfo>& AccountInfo) { return AccountInfo->PlatformUserId == PlatformUserId; });
	}
}

AUTH_LOCAL_USER_TEST_CASE("Auth local user queries return the logged-in account")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: login status and local user 0 -> platform user 0 mapping only verified on Null");
	}

	FAccountId AccountId;
	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&AccountId](const IOnlineServicesPtr& Services)
		{
			IAuthPtr Auth = Services->GetAuthInterface();
			REQUIRE(Auth);
			REQUIRE(AccountId.IsValid());

			const FPlatformUserId PlatformUserId = FPlatformMisc::GetPlatformUserForUserIndex(0);

			TOnlineResult<FAuthGetLocalOnlineUserByOnlineAccountId> ByAccountId = Auth->GetLocalOnlineUserByOnlineAccountId({ AccountId });
			REQUIRE(ByAccountId.IsOk());
			const TSharedRef<FAccountInfo>& AccountInfoByAccountId = ByAccountId.GetOkValue().AccountInfo;
			CHECK(AccountInfoByAccountId->AccountId == AccountId);
			// The just-logged-in user is expected in the stricter LoggedIn state, not just an online one.
			CHECK(AccountInfoByAccountId->LoginStatus == UE::Online::ELoginStatus::LoggedIn);
			CHECK(AccountInfoByAccountId->PlatformUserId == PlatformUserId);

			TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> ByPlatformUserId = Auth->GetLocalOnlineUserByPlatformUserId({ PlatformUserId });
			REQUIRE(ByPlatformUserId.IsOk());
			const TSharedRef<FAccountInfo>& AccountInfoByPlatformUserId = ByPlatformUserId.GetOkValue().AccountInfo;
			CHECK(AccountInfoByPlatformUserId->AccountId == AccountId);
			CHECK(AccountInfoByPlatformUserId->PlatformUserId == PlatformUserId);
			// The just-logged-in user is expected in the stricter LoggedIn state, not just an online one.
			CHECK(AccountInfoByPlatformUserId->LoginStatus == UE::Online::ELoginStatus::LoggedIn);

			TOnlineResult<FAuthGetAllLocalOnlineUsers> AllUsers = Auth->GetAllLocalOnlineUsers({});
			REQUIRE(AllUsers.IsOk());
			const TArray<TSharedRef<FAccountInfo>>& AccountInfos = AllUsers.GetOkValue().AccountInfo;
			CHECK(AuthLocalUserTestsPrivate::ContainsAccount(AccountInfos, AccountId));
			for (const TSharedRef<FAccountInfo>& AccountInfo : AccountInfos)
			{
				// Only online users are listed.
				CHECK(UE::Online::IsOnlineStatus(AccountInfo->LoginStatus));
			}

			// AccountId came from the by-platform-user lookup; the by-account checks above are the independent ones.
			const TSharedRef<FAccountInfo>* ListedForPlatformUser = AuthLocalUserTestsPrivate::FindByPlatformUser(AccountInfos, PlatformUserId);
			REQUIRE(ListedForPlatformUser != nullptr);
			CHECK((*ListedForPlatformUser)->AccountId == AccountId);

			CHECK(Auth->IsLoggedIn(AccountId));
			CHECK(Auth->IsLoggedIn(PlatformUserId));
		});

	RunToCompletion();
}

AUTH_LOCAL_USER_TEST_CASE("Auth local user queries reject an invalid account id and an unused platform user id")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: Errors::InvalidUser codes and platform user id 999 being unmapped only verified on Null");
	}

	FAccountId AccountId;
	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&AccountId](const IOnlineServicesPtr& Services)
		{
			IAuthPtr Auth = Services->GetAuthInterface();
			REQUIRE(Auth);
			REQUIRE(AccountId.IsValid());

			const FAccountId InvalidAccountId;
			REQUIRE_FALSE(InvalidAccountId.IsValid());

			TOnlineResult<FAuthGetLocalOnlineUserByOnlineAccountId> ByAccountId = Auth->GetLocalOnlineUserByOnlineAccountId({ InvalidAccountId });
			REQUIRE(ByAccountId.IsError());
			CHECK(ByAccountId.GetErrorValue() == Errors::InvalidUser());

			TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> ByUnusedPlatformUserId = Auth->GetLocalOnlineUserByPlatformUserId({ AuthLocalUserTestsPrivate::UnusedPlatformUserId });
			REQUIRE(ByUnusedPlatformUserId.IsError());
			CHECK(ByUnusedPlatformUserId.GetErrorValue() == Errors::InvalidUser());

			TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> ByNoPlatformUserId = Auth->GetLocalOnlineUserByPlatformUserId({ PLATFORMUSERID_NONE });
			REQUIRE(ByNoPlatformUserId.IsError());
			CHECK(ByNoPlatformUserId.GetErrorValue() == Errors::InvalidUser());

			CHECK_FALSE(Auth->IsLoggedIn(InvalidAccountId));
			CHECK_FALSE(Auth->IsLoggedIn(AuthLocalUserTestsPrivate::UnusedPlatformUserId));

			// The logged-in user is still listed and logged in after the rejected lookups.
			TOnlineResult<FAuthGetAllLocalOnlineUsers> AllUsers = Auth->GetAllLocalOnlineUsers({});
			REQUIRE(AllUsers.IsOk());
			CHECK(AuthLocalUserTestsPrivate::ContainsAccount(AllUsers.GetOkValue().AccountInfo, AccountId));
			CHECK(Auth->IsLoggedIn(AccountId));
		});

	RunToCompletion();
}

AUTH_LOCAL_USER_TEST_CASE("Auth GetAllLocalOnlineUsers lists both logged-in accounts", "[MultiAccount]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: two local logins mapped to platform users 0 and 1 only verified on Null");
	}

	FAccountId AccountIdA, AccountIdB;
	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceLambda([&AccountIdA, &AccountIdB](const IOnlineServicesPtr& Services)
		{
			IAuthPtr Auth = Services->GetAuthInterface();
			REQUIRE(Auth);
			REQUIRE(AccountIdA.IsValid());
			REQUIRE(AccountIdB.IsValid());
			CHECK(AccountIdA != AccountIdB);

			const FPlatformUserId PlatformUserIdA = FPlatformMisc::GetPlatformUserForUserIndex(0);
			const FPlatformUserId PlatformUserIdB = FPlatformMisc::GetPlatformUserForUserIndex(1);

			TOnlineResult<FAuthGetAllLocalOnlineUsers> AllUsers = Auth->GetAllLocalOnlineUsers({});
			REQUIRE(AllUsers.IsOk());
			const TArray<TSharedRef<FAccountInfo>>& AccountInfos = AllUsers.GetOkValue().AccountInfo;
			CHECK(AccountInfos.Num() >= 2);
			CHECK(AuthLocalUserTestsPrivate::ContainsAccount(AccountInfos, AccountIdA));
			CHECK(AuthLocalUserTestsPrivate::ContainsAccount(AccountInfos, AccountIdB));

			CHECK(Auth->IsLoggedIn(AccountIdA));
			CHECK(Auth->IsLoggedIn(AccountIdB));
			CHECK(Auth->IsLoggedIn(PlatformUserIdA));
			CHECK(Auth->IsLoggedIn(PlatformUserIdB));

			// Each account resolves to its own platform user.
			TOnlineResult<FAuthGetLocalOnlineUserByOnlineAccountId> ByAccountIdA = Auth->GetLocalOnlineUserByOnlineAccountId({ AccountIdA });
			TOnlineResult<FAuthGetLocalOnlineUserByOnlineAccountId> ByAccountIdB = Auth->GetLocalOnlineUserByOnlineAccountId({ AccountIdB });
			REQUIRE(ByAccountIdA.IsOk());
			REQUIRE(ByAccountIdB.IsOk());
			CHECK(ByAccountIdA.GetOkValue().AccountInfo->PlatformUserId == PlatformUserIdA);
			CHECK(ByAccountIdB.GetOkValue().AccountInfo->PlatformUserId == PlatformUserIdB);

			// Both platform users resolve (positive path). AccountIdA/B came from these same lookups in the login
			// helper, so comparing their AccountIds here would be a self-comparison; the swap check is the
			// by-account PlatformUserId pins above and the list cross-check below.
			TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> ByUserA = Auth->GetLocalOnlineUserByPlatformUserId({ PlatformUserIdA });
			TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> ByUserB = Auth->GetLocalOnlineUserByPlatformUserId({ PlatformUserIdB });
			REQUIRE(ByUserA.IsOk());
			REQUIRE(ByUserB.IsOk());

			// Match listed entries on their PlatformUserId field (same map as the lookup, but not its key): catches a key/field swap.
			const TSharedRef<FAccountInfo>* ListedA = AuthLocalUserTestsPrivate::FindByPlatformUser(AccountInfos, PlatformUserIdA);
			const TSharedRef<FAccountInfo>* ListedB = AuthLocalUserTestsPrivate::FindByPlatformUser(AccountInfos, PlatformUserIdB);
			REQUIRE(ListedA != nullptr);
			REQUIRE(ListedB != nullptr);
			CHECK((*ListedA)->AccountId == AccountIdA);
			CHECK((*ListedB)->AccountId == AccountIdB);
		});

	RunToCompletion();
}
