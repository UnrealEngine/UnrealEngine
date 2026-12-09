// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EOSSharedTypes.h"
#include "Online/AuthCommon.h"

namespace UE::Online { template <typename OpType> class TDefaultErrorResult; }
template <typename ResultType> class TFuture;

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_connect_types.h"

namespace UE::Online {

class FOnlineServicesEpicGame;

struct FAuthLoginConnectEpicGameImpl
{
	static constexpr TCHAR Name[] = TEXT("LoginConnectImpl");

	struct Params
	{
		FPlatformUserId PlatformUserId = PLATFORMUSERID_NONE;
		FExternalAuthToken ExternalAuthToken;
		bool bAutoCreateAccount = true;
	};

	struct Result
	{
		EOS_ProductUserId ProductUserId = nullptr;
	};
};

struct FAuthHandleConnectAuthNotifyExpirationImpl
{
	static constexpr TCHAR Name[] = TEXT("HandleConnectAuthNotifyExpirationImpl");

	struct Params
	{
		/** The Product User ID of the local player whose status has changed. */
		EOS_ProductUserId LocalUserId = nullptr;
	};

	struct Result
	{
	};
};

struct FAccountInfoEpicGame final : public FAccountInfo
{
};

class FAccountInfoRegistryEpicGame final : public FAccountInfoRegistry
{
public:
	using Super = FAccountInfoRegistry;

	virtual ~FAccountInfoRegistryEpicGame() = default;

	ONLINESERVICESEPICGAME_API TSharedPtr<FAccountInfoEpicGame> Find(FPlatformUserId PlatformUserId) const;
	ONLINESERVICESEPICGAME_API TSharedPtr<FAccountInfoEpicGame> Find(FAccountId AccountIdHandle) const;
	ONLINESERVICESEPICGAME_API TSharedPtr<FAccountInfoEpicGame> Find(EOS_ProductUserId AccountId) const;

	ONLINESERVICESEPICGAME_API void Register(const TSharedRef<FAccountInfoEpicGame>& UserAuthData);
	ONLINESERVICESEPICGAME_API void Unregister(FAccountId AccountId);
};

class FAuthEpicGame : public FAuthCommon
{
public:
	using Super = FAuthCommon;

	ONLINESERVICESEPICGAME_API FAuthEpicGame(FOnlineServicesEpicGame& InOwningSubsystem);
	virtual ~FAuthEpicGame() = default;

	// Begin IOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;
	// End IOnlineComponent

	// Begin IAuth
	ONLINESERVICESEPICGAME_API virtual void PreShutdown() override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FAuthLogin> Login(FAuthLogin::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FAuthLogout> Logout(FAuthLogout::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FAuthCreateAccount> CreateAccount(FAuthCreateAccount::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FAuthGetLinkAccountContinuationId> GetLinkAccountContinuationId(FAuthGetLinkAccountContinuationId::Params&& Params) const override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FAuthGetRelyingParty> GetRelyingParty(FAuthGetRelyingParty::Params&& Params) const override;
	// End IAuth

protected:
	// internal operations.
	ONLINESERVICESEPICGAME_API TFuture<TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>> LoginConnectImpl(FAuthLoginConnectEpicGameImpl::Params&& LoginParams);
	ONLINESERVICESEPICGAME_API FAccountId CreateAccountId(const EOS_ProductUserId ProductUserId);

protected:

	// Service event handling.
	ONLINESERVICESEPICGAME_API void RegisterHandlers();
	ONLINESERVICESEPICGAME_API void UnregisterHandlers();
	ONLINESERVICESEPICGAME_API void OnConnectLoginStatusChanged(const EOS_Connect_LoginStatusChangedCallbackInfo* Data);
	ONLINESERVICESEPICGAME_API void OnConnectAuthNotifyExpiration(const EOS_Connect_AuthExpirationCallbackInfo* Data);

protected:
#if !UE_BUILD_SHIPPING
	static ONLINESERVICESEPICGAME_API void CheckMetadata();
#endif

	template <typename ValueType>
	using TLocalUserArray = TSparseArray<ValueType, TInlineSparseArrayAllocator<MAX_LOCAL_PLAYERS>>;

	struct FLoginContinuationData
	{
		FLoginContinuationId ContinuationId;
		EOS_ContinuanceToken ContinuanceToken;
	};

	struct FUserScopedData
	{
		FLoginContinuationId LastLoginContinuationId;
		TArray<FLoginContinuationData> LoginContinuations;
	};

	uint32 NextLoginContinuationId = 1;
	ONLINESERVICESEPICGAME_API virtual const FAccountInfoRegistry& GetAccountInfoRegistry() const override;

	ONLINESERVICESEPICGAME_API FUserScopedData* GetUserScopedData(FPlatformUserId PlatformUserId);
	ONLINESERVICESEPICGAME_API const FUserScopedData* GetUserScopedData(FPlatformUserId PlatformUserId) const;
	ONLINESERVICESEPICGAME_API FUserScopedData* GetOrCreateUserScopedData(FPlatformUserId PlatformUserId);

	EOS_HConnect ConnectHandle = nullptr;

	FAccountInfoRegistryEpicGame AccountInfoRegistry;
	TLocalUserArray<FUserScopedData> UserScopedData;

	FEOSEventRegistrationPtr OnConnectLoginStatusChangedEOSEventRegistration;
	FEOSEventRegistrationPtr OnConnectAuthNotifyExpirationEOSEventRegistration;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FAuthLoginConnectEpicGameImpl::Params)
	ONLINE_STRUCT_FIELD(FAuthLoginConnectEpicGameImpl::Params, PlatformUserId),
	ONLINE_STRUCT_FIELD(FAuthLoginConnectEpicGameImpl::Params, ExternalAuthToken),
	ONLINE_STRUCT_FIELD(FAuthLoginConnectEpicGameImpl::Params, bAutoCreateAccount)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthLoginConnectEpicGameImpl::Result)
	ONLINE_STRUCT_FIELD(FAuthLoginConnectEpicGameImpl::Result, ProductUserId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthHandleConnectAuthNotifyExpirationImpl::Params)
	ONLINE_STRUCT_FIELD(FAuthHandleConnectAuthNotifyExpirationImpl::Params, LocalUserId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthHandleConnectAuthNotifyExpirationImpl::Result)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAccountInfoEpicGame)
	ONLINE_STRUCT_FIELD(FAccountInfoEpicGame, AccountId),
	ONLINE_STRUCT_FIELD(FAccountInfoEpicGame, PlatformUserId),
	ONLINE_STRUCT_FIELD(FAccountInfoEpicGame, LoginStatus),
	ONLINE_STRUCT_FIELD(FAccountInfoEpicGame, Attributes)
END_ONLINE_STRUCT_META()

/* Meta*/ }

/* UE::Online */ }
