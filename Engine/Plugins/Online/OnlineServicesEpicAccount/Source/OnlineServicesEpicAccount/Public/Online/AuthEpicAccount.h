// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/AuthCommon.h"
#include "Online/AuthEpicCommonTypes.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_auth_types.h"
#include "eos_userinfo_types.h"

#define UE_API ONLINESERVICESEPICACCOUNT_API

namespace UE::Online {

class FOnlineServicesEpicAccount;

namespace ELinkAccountTag
{
// An internal account is an account which has nothing external allowing the user to login on the epicgames.com website.
UE_API extern const FName InternalAccount;
}

struct FAuthLoginEpicAccountImpl
{
	static constexpr TCHAR Name[] = TEXT("LoginEpicAccountImpl");

	struct Params
	{
		FPlatformUserId PlatformUserId = PLATFORMUSERID_NONE;
		FName CredentialsType;
		FString CredentialsId;
		TVariant<FString, FExternalAuthToken> CredentialsToken;
		TArray<FString> Scopes;
		bool bAutoLinkAccount = true;
	};

	struct Result
	{
		EOS_EpicAccountId EpicAccountId = nullptr;
	};
};

struct FAuthLogoutEpicAccountImpl
{
	static constexpr TCHAR Name[] = TEXT("LogoutEpicAccountImpl");

	struct Params
	{
		EOS_EpicAccountId EpicAccountId = nullptr;
	};

	struct Result
	{
	};
};

struct FAccountInfoEpicAccount final : public FAccountInfo
{
};

class FAccountInfoRegistryEpicAccount final : public FAccountInfoRegistry
{
public:
	using Super = FAccountInfoRegistry;

	virtual ~FAccountInfoRegistryEpicAccount() = default;

	UE_API TSharedPtr<FAccountInfoEpicAccount> Find(FPlatformUserId PlatformUserId) const;
	UE_API TSharedPtr<FAccountInfoEpicAccount> Find(FAccountId AccountIdHandle) const;
	UE_API TSharedPtr<FAccountInfoEpicAccount> Find(EOS_EpicAccountId AccountId) const;

	UE_API void Register(const TSharedRef<FAccountInfoEpicAccount>& UserAuthData);
	UE_API void Unregister(FAccountId AccountId);
};

class FAuthEpicAccount : public FAuthCommon
{
public:
	using Super = FAuthCommon;

	UE_API FAuthEpicAccount(FOnlineServicesEpicAccount& InOwningSubsystem);
	virtual ~FAuthEpicAccount() = default;

	// Begin IOnlineComponent
	UE_API virtual void Initialize() override;
	// End IOnlineComponent

	// Begin IAuth
	UE_API virtual TOnlineAsyncOpHandle<FAuthLogin> Login(FAuthLogin::Params&& Params) override;
	UE_API virtual TOnlineAsyncOpHandle<FAuthLogout> Logout(FAuthLogout::Params&& Params) override;
	UE_API virtual TOnlineAsyncOpHandle<FAuthLinkAccount> LinkAccount(FAuthLinkAccount::Params&& Params) override;
	UE_API virtual TOnlineAsyncOpHandle<FAuthQueryExternalServerAuthTicket> QueryExternalServerAuthTicket(FAuthQueryExternalServerAuthTicket::Params&& Params) override;
	UE_API virtual TOnlineAsyncOpHandle<FAuthQueryExternalAuthToken> QueryExternalAuthToken(FAuthQueryExternalAuthToken::Params&& Params) override;
	UE_API virtual TOnlineResult<FAuthGetLinkAccountContinuationId> GetLinkAccountContinuationId(FAuthGetLinkAccountContinuationId::Params&& Params) const override;
	UE_API virtual TOnlineResult<FAuthGetRelyingParty> GetRelyingParty(FAuthGetRelyingParty::Params&& Params) const override;
	// End IAuth

protected:
	UE_API TFuture<TDefaultErrorResult<FAuthLoginEpicAccountImpl>> LoginEpicAccountImpl(const FAuthLoginEpicAccountImpl::Params& LoginParams);
	UE_API TFuture<TDefaultErrorResult<FAuthLogoutEpicAccountImpl>> LogoutEpicAccountImpl(const FAuthLogoutEpicAccountImpl::Params& LogoutParams);
	UE_API TDefaultErrorResult<FAuthGetExternalAuthTokenImpl> GetExternalAuthTokenImpl(const FAuthGetExternalAuthTokenImpl::Params& Params);

protected:
	template <typename ValueType>
	using TLocalUserArray = TSparseArray<ValueType, TInlineSparseArrayAllocator<MAX_LOCAL_PLAYERS>>;

	struct FLoginContinuationData
	{
		FLoginContinuationId ContinuationId;
		EOS_ContinuanceToken ContinuanceToken;
		EOS_ELinkAccountFlags LinkAccountFlags = EOS_ELinkAccountFlags::EOS_LA_NoFlags;
	};

	struct FUserScopedData
	{
		FLoginContinuationId LastLoginContinuationId;
		TArray<FLoginContinuationData> LoginContinuations;
	};

	uint32 NextLoginContinuationId = 1;
	UE_API virtual const FAccountInfoRegistry& GetAccountInfoRegistry() const override;

	UE_API FUserScopedData* GetUserScopedData(FPlatformUserId PlatformUserId);
	UE_API const FUserScopedData* GetUserScopedData(FPlatformUserId PlatformUserId) const;
	UE_API FUserScopedData* GetOrCreateUserScopedData(FPlatformUserId PlatformUserId);

	EOS_HAuth AuthHandle = nullptr;
	EOS_HUserInfo UserInfoHandle = nullptr;

	FAccountInfoRegistryEpicAccount AccountInfoRegistry;
	TLocalUserArray<FUserScopedData> UserScopedData;
};

using FAuthEpicAccountPtr = TSharedPtr<FAuthEpicAccount>;

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FAuthLoginEpicAccountImpl::Params)
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Params, PlatformUserId),
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Params, CredentialsType),
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Params, CredentialsId),
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Params, CredentialsToken),
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Params, Scopes),
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Params, bAutoLinkAccount)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthLoginEpicAccountImpl::Result)
ONLINE_STRUCT_FIELD(FAuthLoginEpicAccountImpl::Result, EpicAccountId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthLogoutEpicAccountImpl::Params)
ONLINE_STRUCT_FIELD(FAuthLogoutEpicAccountImpl::Params, EpicAccountId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthLogoutEpicAccountImpl::Result)
END_ONLINE_STRUCT_META()

/* Meta*/ }

/* UE::Online */ }

#undef UE_API
