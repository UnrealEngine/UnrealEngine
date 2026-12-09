// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/AuthEpicAccount.h"

#include "Algo/Find.h"
#include "Algo/RemoveIf.h"
#include "Algo/Transform.h"
#include "Containers/StaticArray.h"
#include "EOSShared.h"
#include "EOSSharedTypes.h"
#include "IEOSSDKManager.h"
#include "Misc/CommandLine.h"
#include "Online/OnlineIdEpicAccount.h"
#include "Online/AuthErrors.h"
#include "Online/EOSAuthLoginOptionsCommon.h"
#include "Online/OnlineErrorEpicCommon.h"
#include "Online/OnlineServicesEpicAccount.h"
#include "Online/OnlineUtils.h"
#include "Online/OnlineUtilsCommon.h"

#if __has_include(COMPILED_PLATFORM_HEADER(EOSAuthLoginOptions.h))
#include COMPILED_PLATFORM_HEADER(EOSAuthLoginOptions.h)
#else 
namespace UE::Online
{
    using FPlatformEOSAuthLoginOptions = FEOSAuthLoginOptionsCommon;
}
#endif

#include "eos_sdk.h"
#include "eos_auth.h"
#include "eos_connect.h"
#include "eos_userinfo.h"

namespace UE::Online {

struct FAuthEpicAccountLoginConfig
{
	TArray<FString> DefaultScopes;
	bool bAutoLinkAccount = true;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FAuthEpicAccountLoginConfig)
	ONLINE_STRUCT_FIELD(FAuthEpicAccountLoginConfig, DefaultScopes),
	ONLINE_STRUCT_FIELD(FAuthEpicAccountLoginConfig, bAutoLinkAccount)
END_ONLINE_STRUCT_META()

/* Meta*/ }

#define UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME TEXT("AccountInfoEOS")
#define UE_ONLINE_AUTH_EOS_CONTINUANCE_DATA_KEY_NAME TEXT("ContinuanceToken")
#define UE_ONLINE_AUTH_EOS_SELECTED_ACCOUNT_ID_KEY_NAME TEXT("SelectedAccountId")

namespace ELinkAccountTag
{
const FName InternalAccount = TEXT("InternalAccount");
}

TSharedPtr<FAccountInfoEpicAccount> FAccountInfoRegistryEpicAccount::Find(FPlatformUserId PlatformUserId) const
{
	return StaticCastSharedPtr<FAccountInfoEpicAccount>(Super::Find(PlatformUserId));
}

TSharedPtr<FAccountInfoEpicAccount> FAccountInfoRegistryEpicAccount::Find(FAccountId AccountId) const
{
	return StaticCastSharedPtr<FAccountInfoEpicAccount>(Super::Find(AccountId));
}

TSharedPtr<FAccountInfoEpicAccount> FAccountInfoRegistryEpicAccount::Find(EOS_EpicAccountId EpicAccountId) const
{
	return Find(FindAccountId(EOnlineServices::EpicAccount, EpicAccountId));
}

void FAccountInfoRegistryEpicAccount::Register(const TSharedRef<FAccountInfoEpicAccount>& AccountInfo)
{
	FWriteScopeLock Lock(IndexLock);
	DoRegister(AccountInfo);
}

void FAccountInfoRegistryEpicAccount::Unregister(FAccountId AccountId)
{
	if (TSharedPtr<FAccountInfoEpicAccount> AccountInfo = Find(AccountId))
	{
		FWriteScopeLock Lock(IndexLock);
		DoUnregister(AccountInfo.ToSharedRef());
	}
	else
	{
		UE_LOGF(LogOnlineServices, Warning, "[%s] Failed to find account [%ls].",
			__FUNCTION__, *ToLogString(AccountId));
	}
}

FAuthEpicAccount::FAuthEpicAccount(FOnlineServicesEpicAccount& InServices)
	: Super(InServices)
{
}

void FAuthEpicAccount::Initialize()
{
	Super::Initialize();

	AuthHandle = EOS_Platform_GetAuthInterface(*GetServices<FOnlineServicesEpicCommon>().GetEOSPlatformHandle());
	check(AuthHandle != nullptr);

	UserInfoHandle = EOS_Platform_GetUserInfoInterface(*GetServices<FOnlineServicesEpicCommon>().GetEOSPlatformHandle());
	check(UserInfoHandle != nullptr);
}

TOnlineAsyncOpHandle<FAuthLogin> FAuthEpicAccount::Login(FAuthLogin::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthLogin> Op = GetOp<FAuthLogin>(MoveTemp(Params));
	// Step 1: Set up operation data.
	Op->Then([this](TOnlineAsyncOp<FAuthLogin>& InAsyncOp)
	{
		const FAuthLogin::Params& Params = InAsyncOp.GetParams();

		// Check that user is valid.
		if (!Params.PlatformUserId.IsValid())
		{
			InAsyncOp.SetError(Errors::InvalidParams());
			return;
		}

		TSharedPtr<FAccountInfoEpicAccount> AccountInfoEOS = AccountInfoRegistry.Find(Params.PlatformUserId);
		if (AccountInfoEOS)
		{
			InAsyncOp.SetError(Errors::Auth::AlreadyLoggedIn());
			return;
		}

		AccountInfoEOS = MakeShared<FAccountInfoEpicAccount>();
		AccountInfoEOS->PlatformUserId = Params.PlatformUserId;
		AccountInfoEOS->LoginStatus = ELoginStatus::NotLoggedIn;

		// New login attempt - Clear the continuance token for the last login attempt for the user.
		if (FUserScopedData* UserData = GetUserScopedData(Params.PlatformUserId))
		{
			UserData->LastLoginContinuationId = FLoginContinuationId();
		}

		// Set user auth data on operation.
		InAsyncOp.Data.Set<TSharedRef<FAccountInfoEpicAccount>>(UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME, AccountInfoEOS.ToSharedRef());
	})
	// Step 2: Login EpicAccount.
	.Then([this](TOnlineAsyncOp<FAuthLogin>& InAsyncOp)
	{
		TPromise<void> Promise;
		TFuture<void> Future = Promise.GetFuture();

		const FAuthLogin::Params& Params = InAsyncOp.GetParams();

		FAuthEpicAccountLoginConfig AuthEpicAccountLoginConfig;
		LoadConfig(AuthEpicAccountLoginConfig, TEXT("Login"));

		FAuthLoginEpicAccountImpl::Params LoginParams;
		LoginParams.PlatformUserId = Params.PlatformUserId;
		LoginParams.CredentialsType = Params.CredentialsType;
		LoginParams.CredentialsId = Params.CredentialsId;
		LoginParams.CredentialsToken = Params.CredentialsToken;
		LoginParams.Scopes = !Params.Scopes.IsEmpty() ? Params.Scopes : AuthEpicAccountLoginConfig.DefaultScopes;
		LoginParams.bAutoLinkAccount = AuthEpicAccountLoginConfig.bAutoLinkAccount;

		LoginEpicAccountImpl(LoginParams)
		.Next([this, Promise = MoveTemp(Promise), WeakOp = InAsyncOp.AsWeak()](TDefaultErrorResult<FAuthLoginEpicAccountImpl>&& LoginResult) mutable -> void
		{
			if (TSharedPtr<TOnlineAsyncOp<FAuthLogin>> Op = WeakOp.Pin())
			{
				const TSharedRef<FAccountInfoEpicAccount>& AccountInfoEOS = GetOpDataChecked<TSharedRef<FAccountInfoEpicAccount>>(*Op, UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME);

				if (LoginResult.IsError())
				{
					UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::Login] Failure: LoginEpicAccountImpl %ls", *LoginResult.GetErrorValue().GetLogString());
					Op->SetError(MoveTemp(LoginResult.GetErrorValue()));
				}
				else
				{
					// Successful login.
					AccountInfoEOS->AccountId = CreateAccountId(LoginResult.GetOkValue().EpicAccountId);
				}
			}

			Promise.EmplaceValue();
		});

		return Future;
	})
	// Step 6: bookkeeping and notifications.
	.Then([this](TOnlineAsyncOp<FAuthLogin>& InAsyncOp)
	{
		const TSharedRef<FAccountInfoEpicAccount>& AccountInfoEOS = GetOpDataChecked<TSharedRef<FAccountInfoEpicAccount>>(InAsyncOp, UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME);
		AccountInfoEOS->LoginStatus = ELoginStatus::LoggedIn;
		AccountInfoRegistry.Register(AccountInfoEOS);

		UE_LOGF(LogOnlineServices, Log, "[FAuthEpicAccount::Login] Successfully logged in as [%ls]", *ToLogString(AccountInfoEOS->AccountId));
		OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfoEOS, AccountInfoEOS->LoginStatus });
		InAsyncOp.SetResult(FAuthLogin::Result{AccountInfoEOS});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FAuthLogout> FAuthEpicAccount::Logout(FAuthLogout::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthLogout> Op = GetOp<FAuthLogout>(MoveTemp(Params));
	// Step 1: Validate and look up the user.
	Op->Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp)
	{
		const FAuthLogout::Params& Params = InAsyncOp.GetParams();

		TSharedPtr<FAccountInfoEpicAccount> AccountInfoEOS = AccountInfoRegistry.Find(Params.LocalAccountId);
		if (!AccountInfoEOS)
		{
			InAsyncOp.SetError(Errors::InvalidUser());
			return;
		}

		InAsyncOp.Data.Set<TSharedRef<FAccountInfoEpicAccount>>(UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME, AccountInfoEOS.ToSharedRef());
	})
	// Step 2: Call EOS_Auth_Logout. Best-effort — log failures but continue to cleanup steps.
	.Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp)
	{
		TPromise<void> Promise;
		TFuture<void> Future = Promise.GetFuture();

		const TSharedRef<FAccountInfoEpicAccount>& AccountInfoEOS = GetOpDataChecked<TSharedRef<FAccountInfoEpicAccount>>(InAsyncOp, UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME);
		const EOS_EpicAccountId EpicAccountId = GetEpicAccountIdChecked(AccountInfoEOS->AccountId);

		LogoutEpicAccountImpl(FAuthLogoutEpicAccountImpl::Params{ EpicAccountId })
		.Next([Promise = MoveTemp(Promise)](TDefaultErrorResult<FAuthLogoutEpicAccountImpl>&& LogoutResult) mutable -> void
		{
			if (LogoutResult.IsError())
			{
				UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::Logout] EOS_Auth_Logout failed: %ls. Continuing with logout cleanup.", *LogoutResult.GetErrorValue().GetLogString());
			}

			Promise.EmplaceValue();
		});

		return Future;
	})
	// Step 3: Delete persistent auth credentials if requested.
	.Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp)
	{
		const FAuthLogout::Params& Params = InAsyncOp.GetParams();
		if (!Params.bDestroyAuth)
		{
			return MakeFulfilledPromise<void>().GetFuture();
		}

		TPromise<void> Promise;
		TFuture<void> Future = Promise.GetFuture();

		EOS_Auth_DeletePersistentAuthOptions DeleteOptions = {};
		DeleteOptions.ApiVersion = 2;
		UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_DELETEPERSISTENTAUTH_API_LATEST, 2);

		EOS_Async(EOS_Auth_DeletePersistentAuth, AuthHandle, DeleteOptions,
		[Promise = MoveTemp(Promise)](const EOS_Auth_DeletePersistentAuthCallbackInfo* Data) mutable -> void
		{
			if (Data->ResultCode != EOS_EResult::EOS_Success)
			{
				UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::Logout] Failure: DeletePersistentAuth %s", LexToUtf8String(Data->ResultCode));
			}
			else
			{
				UE_LOGF(LogOnlineServices, Log, "[FAuthEpicAccount::Logout] Persistent auth credentials deleted.");
			}
			Promise.EmplaceValue();
		});

		return Future;
	})
	// Step 4: Bookkeeping and notifications.
	.Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp)
	{
		const TSharedRef<FAccountInfoEpicAccount>& AccountInfoEOS = GetOpDataChecked<TSharedRef<FAccountInfoEpicAccount>>(InAsyncOp, UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME);

		AccountInfoEOS->LoginStatus = ELoginStatus::NotLoggedIn;
		AccountInfoRegistry.Unregister(AccountInfoEOS->AccountId);

		UE_LOGF(LogOnlineServices, Log, "[FAuthEpicAccount::Logout] Successfully logged out. AccountId: %ls", *ToLogString(AccountInfoEOS->AccountId));
		OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfoEOS, AccountInfoEOS->LoginStatus });
		InAsyncOp.SetResult(FAuthLogout::Result{});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FAuthLinkAccount> FAuthEpicAccount::LinkAccount(FAuthLinkAccount::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthLinkAccount> Op = GetOp<FAuthLinkAccount>(MoveTemp(Params));
	// Step 1: Set up operation data.
	Op->Then([this](TOnlineAsyncOp<FAuthLinkAccount>& InAsyncOp)
	{
		const FAuthLinkAccount::Params& Params = InAsyncOp.GetParams();

		// Check that user is valid.
		if (!Params.PlatformUserId.IsValid())
		{
			InAsyncOp.SetError(Errors::InvalidParams());
			return;
		}

		// Check that user scoped data exists for user.
		FUserScopedData* UserData = GetUserScopedData(Params.PlatformUserId);
		if (UserData == nullptr)
		{
			InAsyncOp.SetError(Errors::InvalidParams());
			return;
		}

		// Make sure continuation exists.
		const FLoginContinuationData* ContinuanceData = Algo::FindByPredicate(UserData->LoginContinuations, [&Params](const FLoginContinuationData& Continuation)->bool { return Continuation.ContinuationId == Params.ContinuationId; });
		if (ContinuanceData == nullptr)
		{
			InAsyncOp.SetError(Errors::InvalidParams());
			return;
		}

		InAsyncOp.Data.Set<FLoginContinuationData>(UE_ONLINE_AUTH_EOS_CONTINUANCE_DATA_KEY_NAME, *ContinuanceData);
	})
	// Step 2: Call link account.
	.Then([this](TOnlineAsyncOp<FAuthLinkAccount>& InAsyncOp, TPromise<const EOS_Auth_LinkAccountCallbackInfo*>&& Promise)
	{
		const FAuthLinkAccount::Params& Params = InAsyncOp.GetParams();
		const FLoginContinuationData& LoginContinuationData = GetOpDataChecked<FLoginContinuationData>(InAsyncOp, UE_ONLINE_AUTH_EOS_CONTINUANCE_DATA_KEY_NAME);
		TSharedPtr<FAccountInfoEpicAccount> AccountInfoEOS = AccountInfoRegistry.Find(Params.PlatformUserId);

		EOS_Auth_LinkAccountOptions LinkAccountOptions = {};
		LinkAccountOptions.ApiVersion = 1;
		LinkAccountOptions.ContinuanceToken = LoginContinuationData.ContinuanceToken;
		LinkAccountOptions.LinkAccountFlags = (!Params.Tags.Contains(ELinkAccountTag::InternalAccount)) ? LoginContinuationData.LinkAccountFlags : EOS_ELinkAccountFlags::EOS_LA_NoFlags;
		LinkAccountOptions.LocalUserId = AccountInfoEOS ? GetEpicAccountIdChecked(AccountInfoEOS->AccountId) : nullptr;
		UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_LINKACCOUNT_API_LATEST, 1);

		EOS_Async(EOS_Auth_LinkAccount, AuthHandle, LinkAccountOptions, MoveTemp(Promise));
	})
	// Step 3: Handle link account result.
	.Then([this](TOnlineAsyncOp<FAuthLinkAccount>& InAsyncOp, const EOS_Auth_LinkAccountCallbackInfo* Data)
	{
		UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicAccount::LinkAccount] EOS_Auth_LinkAccount Result: [%s]", LexToUtf8String(Data->ResultCode));

		if (Data->ResultCode == EOS_EResult::EOS_Success)
		{
			InAsyncOp.Data.Set<EOS_EpicAccountId>(UE_ONLINE_AUTH_EOS_SELECTED_ACCOUNT_ID_KEY_NAME, Data->SelectedAccountId);
		}
		else
		{
			InAsyncOp.SetError(Errors::FromEOSResult(Data->ResultCode));
		}
	})
	// Step 4: Link account success handling / user info setup.
	.Then([this](TOnlineAsyncOp<FAuthLinkAccount>& InAsyncOp)
	{
		const FAuthLinkAccount::Params& Params = InAsyncOp.GetParams();

		// Remove continuance token.
		FUserScopedData* UserData = GetUserScopedData(Params.PlatformUserId);
		check(UserData);
		UserData->LastLoginContinuationId = FLoginContinuationId();
		UserData->LoginContinuations.SetNum(Algo::RemoveIf(UserData->LoginContinuations, [&Params](const FLoginContinuationData& Continuation)
		{
			return Continuation.ContinuationId == Params.ContinuationId;
		}));

		// Create or fetch FAccountInfoEpicAccount for user.
		const EOS_EpicAccountId SelectedUserAccount = GetOpDataChecked<EOS_EpicAccountId>(InAsyncOp, UE_ONLINE_AUTH_EOS_SELECTED_ACCOUNT_ID_KEY_NAME);
		TSharedPtr<FAccountInfoEpicAccount> AccountInfoEOS = AccountInfoRegistry.Find(Params.PlatformUserId);
		const bool bWasLoggedIn = AccountInfoEOS && GetEpicAccountIdChecked(AccountInfoEOS->AccountId) == SelectedUserAccount;
		const bool bChoseDifferentAccount = bWasLoggedIn && GetEpicAccountIdChecked(AccountInfoEOS->AccountId) != SelectedUserAccount;

		// Notify logout of previous account.
		if (AccountInfoEOS && bChoseDifferentAccount)
		{
			AccountInfoEOS->LoginStatus = ELoginStatus::NotLoggedIn;
			OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfoEOS.ToSharedRef(), AccountInfoEOS->LoginStatus });
			AccountInfoRegistry.Unregister(AccountInfoEOS->AccountId);
			AccountInfoEOS = nullptr;
		}

		// Setup user account if user is not already logged in.
		if (AccountInfoEOS == nullptr)
		{
			AccountInfoEOS = MakeShared<FAccountInfoEpicAccount>();
			AccountInfoEOS->PlatformUserId = Params.PlatformUserId;
			AccountInfoEOS->AccountId = FindAccountId(EOnlineServices::EpicAccount, SelectedUserAccount);
			AccountInfoEOS->LoginStatus = ELoginStatus::NotLoggedIn;
		}

		// Set user auth data on operation.
		InAsyncOp.Data.Set<TSharedRef<FAccountInfoEpicAccount>>(UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME, AccountInfoEOS.ToSharedRef());
	})
	// Step 7: Fetch dependent data.
	.Then([this](TOnlineAsyncOp<FAuthLinkAccount>& InAsyncOp)
	{
		const TSharedRef<FAccountInfoEpicAccount>& AccountInfoEOS = GetOpDataChecked<TSharedRef<FAccountInfoEpicAccount>>(InAsyncOp, UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME);

		if (AccountInfoEOS->LoginStatus == ELoginStatus::NotLoggedIn)
		{
			const EOS_EpicAccountId LocalUserEpicAccountId = GetEpicAccountIdChecked(AccountInfoEOS->AccountId);
			// Get display name
			EOS_UserInfo_CopyBestDisplayNameOptions Options = {};
			Options.ApiVersion = 1;
			UE_EOS_CHECK_API_MISMATCH(EOS_USERINFO_COPYBESTDISPLAYNAME_API_LATEST, 1);
			Options.LocalUserId = LocalUserEpicAccountId;
			Options.TargetUserId = LocalUserEpicAccountId;

			EOS_UserInfo_BestDisplayName* BestDisplayName;
			EOS_EResult CopyBestDisplayNameResult = EOS_UserInfo_CopyBestDisplayName(UserInfoHandle, &Options, &BestDisplayName);

			if (CopyBestDisplayNameResult == EOS_EResult::EOS_UserInfo_BestDisplayNameIndeterminate)
			{
				EOS_UserInfo_CopyBestDisplayNameWithPlatformOptions WithPlatformOptions = {};
				WithPlatformOptions.ApiVersion = 1;
				UE_EOS_CHECK_API_MISMATCH(EOS_USERINFO_COPYBESTDISPLAYNAMEWITHPLATFORM_API_LATEST, 1);
				WithPlatformOptions.LocalUserId = LocalUserEpicAccountId;
				WithPlatformOptions.TargetUserId = LocalUserEpicAccountId;
				WithPlatformOptions.TargetPlatformType = EOS_OPT_Epic;

				CopyBestDisplayNameResult = EOS_UserInfo_CopyBestDisplayNameWithPlatform(UserInfoHandle, &WithPlatformOptions, &BestDisplayName);
			}

			if (CopyBestDisplayNameResult == EOS_EResult::EOS_Success)
			{
				AccountInfoEOS->Attributes.Emplace(AccountAttributeData::DisplayName, *GetBestDisplayNameStr(*BestDisplayName));
				EOS_UserInfo_BestDisplayName_Release(BestDisplayName);
			}
			else
			{
				FOnlineError CopyUserInfoError(Errors::FromEOSResult(CopyBestDisplayNameResult));
				UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::LinkAccount] Failure: EOS_UserInfo_CopyBestDisplayName %ls", *CopyUserInfoError.GetLogString());

				TPromise<void> Promise;
				TFuture<void> Future = Promise.GetFuture();
				LogoutEpicAccountImpl(FAuthLogoutEpicAccountImpl::Params{ LocalUserEpicAccountId })
				.Next([AsyncOp = InAsyncOp.AsShared(), Error = MoveTemp(CopyUserInfoError), Promise = MoveTemp(Promise)](TDefaultErrorResult<FAuthLogoutEpicAccountImpl>&&) mutable -> void
				{
					AsyncOp->SetError(MoveTemp(Error));
					Promise.EmplaceValue();
				});

				return Future;
			}
		}

		return MakeFulfilledPromise<void>().GetFuture();
	})
	// Step 8: bookkeeping and notifications.
	.Then([this](TOnlineAsyncOp<FAuthLinkAccount>& InAsyncOp)
	{
		const TSharedRef<FAccountInfoEpicAccount>& AccountInfoEOS = GetOpDataChecked<TSharedRef<FAccountInfoEpicAccount>>(InAsyncOp, UE_ONLINE_AUTH_EOS_ACCOUNT_INFO_KEY_NAME);
		const bool bUserWasLoggedIn = AccountInfoEOS->LoginStatus == ELoginStatus::LoggedIn;

		if (bUserWasLoggedIn)
		{
			UE_LOGF(LogOnlineServices, Log, "[FAuthEpicAccount::LinkAccount] Successfully linked account. AccountId: %ls", *ToLogString(AccountInfoEOS->AccountId));
		}
		else
		{
			AccountInfoEOS->LoginStatus = ELoginStatus::LoggedIn;
			AccountInfoRegistry.Register(AccountInfoEOS);
			UE_LOGF(LogOnlineServices, Log, "[FAuthEpicAccount::LinkAccount] Successfully logged in. AccountId: %ls", *ToLogString(AccountInfoEOS->AccountId));
			OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfoEOS, AccountInfoEOS->LoginStatus });
		}

		InAsyncOp.SetResult(FAuthLinkAccount::Result{AccountInfoEOS});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FAuthQueryExternalServerAuthTicket> FAuthEpicAccount::QueryExternalServerAuthTicket(FAuthQueryExternalServerAuthTicket::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthQueryExternalServerAuthTicket> Op = GetJoinableOp<FAuthQueryExternalServerAuthTicket>(MoveTemp(Params));
	if (!Op->IsReady())
	{
		Op->Then([this](TOnlineAsyncOp<FAuthQueryExternalServerAuthTicket>& InAsyncOp)
		{
			const FAuthQueryExternalServerAuthTicket::Params& Params = InAsyncOp.GetParams();
			TSharedPtr<FAccountInfoEpicAccount> AccountInfoEOS = AccountInfoRegistry.Find(Params.LocalAccountId);
			if (!AccountInfoEOS)
			{
				InAsyncOp.SetError(Errors::InvalidParams());
				return;
			}

			EOS_Auth_CopyUserAuthTokenOptions CopyUserAuthTokenOptions = {};
			CopyUserAuthTokenOptions.ApiVersion = 1;
			UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_COPYUSERAUTHTOKEN_API_LATEST, 1);

			EOS_Auth_Token* AuthToken = nullptr;

			EOS_EResult Result = EOS_Auth_CopyUserAuthToken(AuthHandle, &CopyUserAuthTokenOptions, GetEpicAccountIdChecked(AccountInfoEOS->AccountId), &AuthToken);
			if (Result == EOS_EResult::EOS_Success)
			{
				ON_SCOPE_EXIT
				{
					EOS_Auth_Token_Release(AuthToken);
				};

				FExternalServerAuthTicket ExternalServerAuthTicket;
				ExternalServerAuthTicket.Type = ExternalLoginType::Epic;
				ExternalServerAuthTicket.Data = UTF8_TO_TCHAR(AuthToken->AccessToken);
				InAsyncOp.SetResult(FAuthQueryExternalServerAuthTicket::Result{ MoveTemp(ExternalServerAuthTicket) });
			}
			else
			{
				InAsyncOp.SetError(Errors::FromEOSResult(Result));
			}
		})
		.Enqueue(GetSerialQueue());
	}
	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FAuthQueryExternalAuthToken> FAuthEpicAccount::QueryExternalAuthToken(FAuthQueryExternalAuthToken::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthQueryExternalAuthToken> Op = GetJoinableOp<FAuthQueryExternalAuthToken>(MoveTemp(Params));
	if (!Op->IsReady())
	{
		Op->Then([this](TOnlineAsyncOp<FAuthQueryExternalAuthToken>& InAsyncOp)
		{
			const FAuthQueryExternalAuthToken::Params& Params = InAsyncOp.GetParams();
			TSharedPtr<FAccountInfoEpicAccount> AccountInfoEOS = AccountInfoRegistry.Find(Params.LocalAccountId);
			if (!AccountInfoEOS)
			{
				InAsyncOp.SetError(Errors::InvalidParams());
				return;
			}

			// The primary external auth method is an id token.
			if (Params.Method == EExternalAuthTokenMethod::Primary)
			{
				TDefaultErrorResult<FAuthGetExternalAuthTokenImpl> AuthTokenResult = GetExternalAuthTokenImpl(FAuthGetExternalAuthTokenImpl::Params{ GetEpicAccountIdChecked(AccountInfoEOS->AccountId) });
				if (AuthTokenResult.IsError())
				{
					UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::QueryExternalAuthToken] Failure: GetExternalAuthTokenImpl %ls", *AuthTokenResult.GetErrorValue().GetLogString());
					InAsyncOp.SetError(MoveTemp(AuthTokenResult.GetErrorValue()));
					return;
				}

				InAsyncOp.SetResult(FAuthQueryExternalAuthToken::Result{ MoveTemp(AuthTokenResult.GetOkValue().Token) });
			}
			// The secondary external auth method is an EpicAccount refresh token.
			else if (Params.Method == EExternalAuthTokenMethod::Secondary)
			{
				EOS_Auth_CopyUserAuthTokenOptions CopyUserAuthTokenOptions = {};
				CopyUserAuthTokenOptions.ApiVersion = 1;
				UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_COPYUSERAUTHTOKEN_API_LATEST, 1);

				EOS_Auth_Token* AuthToken = nullptr;

				EOS_EResult Result = EOS_Auth_CopyUserAuthToken(AuthHandle, &CopyUserAuthTokenOptions, GetEpicAccountIdChecked(AccountInfoEOS->AccountId), &AuthToken);
				if (Result == EOS_EResult::EOS_Success)
				{
					ON_SCOPE_EXIT
					{
						EOS_Auth_Token_Release(AuthToken);
					};

					FExternalAuthToken ExternalAuthToken;
					ExternalAuthToken.Type = ExternalLoginType::Epic;
					ExternalAuthToken.Data = UTF8_TO_TCHAR(AuthToken->RefreshToken);
					InAsyncOp.SetResult(FAuthQueryExternalAuthToken::Result{ MoveTemp(ExternalAuthToken) });
				}
				else
				{
					InAsyncOp.SetError(Errors::FromEOSResult(Result));
				}
			}
			else
			{
				InAsyncOp.SetError(Errors::InvalidParams());
			}
		})
		.Enqueue(GetSerialQueue());
	}

	return Op->GetHandle();
}

TOnlineResult<FAuthGetLinkAccountContinuationId> FAuthEpicAccount::GetLinkAccountContinuationId(FAuthGetLinkAccountContinuationId::Params&& Params) const
{
	if (!Params.PlatformUserId.IsValid())
	{
		return TOnlineResult<FAuthGetLinkAccountContinuationId>(Errors::InvalidUser());
	}

	const FUserScopedData* UserData = GetUserScopedData(Params.PlatformUserId);
	if (UserData == nullptr)
	{
		UE_LOGF(LogOnlineServices, Verbose, "[%s]: Failed to find user scoped data. PlatformUserId: %ls.", __FUNCTION__, *ToLogString(Params.PlatformUserId));
		return TOnlineResult<FAuthGetLinkAccountContinuationId>(Errors::NotFound());
	}

	if (!UserData->LastLoginContinuationId.IsValid())
	{
		UE_LOGF(LogOnlineServices, Verbose, "[%s]: Failed to find valid login continuation. PlatformUserId: %ls.", __FUNCTION__, *ToLogString(Params.PlatformUserId));
		return TOnlineResult<FAuthGetLinkAccountContinuationId>(Errors::NotFound());
	}

	UE_LOGF(LogOnlineServices, Verbose, "[%s]: Found continuation id. PlatformUserId: %ls, ContinuationId: %ls.", __FUNCTION__, *ToLogString(Params.PlatformUserId), *ToLogString(UserData->LastLoginContinuationId));
	return TOnlineResult<FAuthGetLinkAccountContinuationId>(FAuthGetLinkAccountContinuationId::Result{UserData->LastLoginContinuationId});
}

TOnlineResult<FAuthGetRelyingParty> FAuthEpicAccount::GetRelyingParty(FAuthGetRelyingParty::Params&& Params) const
{
	IEOSSDKManager* Manager = IEOSSDKManager::Get();
	const FString& PlatformConfigName = GetServices<FOnlineServicesEpicAccount>().GetEOSPlatformHandle()->GetConfigName();
	const FEOSSDKPlatformConfig* Config = Manager ? Manager->GetPlatformConfig(PlatformConfigName) : nullptr;
	if (Config == nullptr)
	{
		UE_LOGF(LogOnlineServices, Error, "[%s]: No configuration found for EOS platform %ls.", __FUNCTION__, *PlatformConfigName);
		return TOnlineResult<FAuthGetRelyingParty>(Errors::NotConfigured());
	}

	FString OutRelyingParty = Config->RelyingPartyURI;
	if (OutRelyingParty.IsEmpty())
	{
		UE_LOGF(LogOnlineServices, Warning, "[%s]: Relying party configuration is missing for sandbox %ls", __FUNCTION__, *Config->SandboxId);
		return TOnlineResult<FAuthGetRelyingParty>(Errors::NotConfigured());
	}

	UE_LOGF(LogOnlineServices, VeryVerbose, "[%s]: Using relying party: %ls", __FUNCTION__, *OutRelyingParty);
	return TOnlineResult<FAuthGetRelyingParty>(FAuthGetRelyingParty::Result{MoveTemp(OutRelyingParty)});
}

// TODO: We have the exact same class in AuthEOSGS, should we put it somewhere shared?
class FEpicAccountAuthLoginOptions : public FPlatformEOSAuthLoginOptions
{
public:
	static TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions> Create(
		FName CredentialsType,
		const FString& CredentialsId,
		const TVariant<FString, FExternalAuthToken>& CredentialsToken,
		const TArray<FString>& Scopes);

private:
	static TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions> CreateImpl(
		FName CredentialsType,
		const FString& CredentialsId,
		const TVariant<FString, FExternalAuthToken>& CredentialsToken,
		const TArray<FString>& Scopes);

	FEpicAccountAuthLoginOptions() = default;
};

TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions> FEpicAccountAuthLoginOptions::Create(
	FName CredentialsType,
	const FString& CredentialsId,
	const TVariant<FString, FExternalAuthToken>& CredentialsToken,
	const TArray<FString>& Scopes)
{
	if (CredentialsType == LoginCredentialsType::Auto)
	{
		FString	CommandLineAuthType;
		FString	CommandLineAuthId;
		FString	CommandLineAuthToken;
		FParse::Value(FCommandLine::Get(), TEXT("AUTH_TYPE="), CommandLineAuthType);
		FParse::Value(FCommandLine::Get(), TEXT("AUTH_LOGIN="), CommandLineAuthId);
		FParse::Value(FCommandLine::Get(), TEXT("AUTH_PASSWORD="), CommandLineAuthToken);
		if (!CommandLineAuthId.IsEmpty() && !CommandLineAuthToken.IsEmpty() && !CommandLineAuthType.IsEmpty())
		{
			return CreateImpl(
				*CommandLineAuthType,
				CommandLineAuthId,
				TVariant<FString, FExternalAuthToken>(TInPlaceType<FString>(),
					MoveTemp(CommandLineAuthToken)),
				Scopes);
		}
		else
		{
			return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidCreds());
		}
	}
	else
	{
		return CreateImpl(CredentialsType, CredentialsId, CredentialsToken, Scopes);
	}
}

TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions> FEpicAccountAuthLoginOptions::CreateImpl(
	FName CredentialsType,
	const FString& CredentialsId,
	const TVariant<FString, FExternalAuthToken>& CredentialsToken,
	const TArray<FString>& Scopes)
{
	const FEOSAuthTranslationTraits* TranslatorTraits = GetLoginTranslatorTraits(CredentialsType);
	if (TranslatorTraits == nullptr)
	{
		UE_LOGF(LogOnlineServices, Warning, "FEpicAccountAuthLoginOptions::Create: Failed - Unsupported login type: %ls", *CredentialsType.ToString());
		return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidParams());
	}

	FEpicAccountAuthLoginOptions EOSAuthLoginOptions;
	EOSAuthLoginOptions.CredentialsData.Type = TranslatorTraits->Type;

	if (EnumHasAnyFlags(TranslatorTraits->Flags, EEOSAuthTranslationFlags::SetId))
	{
		const FTCHARToUTF8 Converter(*CredentialsId);
		EOSAuthLoginOptions.IdUtf8.SetNumZeroed(Converter.Length() + 1);
		FCStringAnsi::Strncpy(EOSAuthLoginOptions.IdUtf8.GetData(), Converter.Get(), EOSAuthLoginOptions.IdUtf8.Num());
		EOSAuthLoginOptions.CredentialsData.Id = EOSAuthLoginOptions.IdUtf8.GetData();
	}

	if (EnumHasAnyFlags(TranslatorTraits->Flags, EEOSAuthTranslationFlags::SetTokenFromString))
	{
		if (!CredentialsToken.IsType<FString>())
		{
			UE_LOGF(LogOnlineServices, Warning, "FEpicAccountAuthLoginOptions::Create: Failed - Expected CredentialsToken set to string for Login type: %ls", *CredentialsType.ToString());
			return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidCreds());
		}

		const FTCHARToUTF8 Converter(*CredentialsToken.Get<FString>());
		EOSAuthLoginOptions.TokenUtf8.SetNumZeroed(Converter.Length() + 1);
		FCStringAnsi::Strncpy(EOSAuthLoginOptions.TokenUtf8.GetData(), Converter.Get(), EOSAuthLoginOptions.TokenUtf8.Num());
		EOSAuthLoginOptions.CredentialsData.Token = EOSAuthLoginOptions.TokenUtf8.GetData();
	}

	if (EnumHasAnyFlags(TranslatorTraits->Flags, EEOSAuthTranslationFlags::SetTokenFromExternalAuth))
	{
		if (!CredentialsToken.IsType<FExternalAuthToken>())
		{
			UE_LOGF(LogOnlineServices, Warning, "FEpicAccountAuthLoginOptions::Create: Failed - Expected CredentialsToken set to ExternalAuthToken for Login type: %ls", *CredentialsType.ToString());
			return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidCreds());
		}

		const FExternalAuthToken& ExternalAuthToken = CredentialsToken.Get<FExternalAuthToken>();
		const FEOSExternalAuthTranslationTraits* ExternalAuthTranslationTraits = GetExternalAuthTranslationTraits(ExternalAuthToken.Type);
		if (ExternalAuthTranslationTraits == nullptr)
		{
			UE_LOGF(LogOnlineServices, Warning, "FEpicAccountAuthLoginOptions::Create: Failed - Unsuppoerted external auth type: %ls", *ExternalAuthToken.Type.ToString());
			return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidCreds());
		}

		EOSAuthLoginOptions.TokenUtf8.SetNumZeroed(ExternalAuthToken.Data.Len() + 1);
		FCStringAnsi::Strncpy(EOSAuthLoginOptions.TokenUtf8.GetData(), TCHAR_TO_UTF8(*ExternalAuthToken.Data), EOSAuthLoginOptions.TokenUtf8.Num());
		EOSAuthLoginOptions.CredentialsData.Token = EOSAuthLoginOptions.TokenUtf8.GetData();
		EOSAuthLoginOptions.CredentialsData.ExternalType = ExternalAuthTranslationTraits->Type;
		EOSAuthLoginOptions.LinkAccountFlags = ExternalAuthTranslationTraits->LinkAccountFlags;
	}

	if (!InitSystemAuthCredentialOptions(EOSAuthLoginOptions))
	{
		UE_LOGF(LogOnlineServices, Warning, "FEpicAccountAuthLoginOptions::Create: Failed - Failed to initialize system credential options");
		return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidCreds());
	}

	// Translate scopes.
	bool bAllScopesValid = true;
	for (const FString& Scope : Scopes)
	{
		EOS_EAuthScopeFlags ScopeFlags;
		if (LexFromString(ScopeFlags, Scope))
		{
			EOSAuthLoginOptions.ScopeFlags |= ScopeFlags;
		}
		else
		{
			UE_LOGF(LogOnlineServices, Warning, "FEpicAccountAuthLoginOptions::Create: Failed - Unknown scope: %ls", *Scope);
			bAllScopesValid = false;
		}
	}
	if (!bAllScopesValid)
	{
		return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(Errors::InvalidCreds());
	}

	return TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions>(MoveTemp(EOSAuthLoginOptions));
}

TFuture<TDefaultErrorResult<FAuthLoginEpicAccountImpl>> FAuthEpicAccount::LoginEpicAccountImpl(const FAuthLoginEpicAccountImpl::Params& LoginParams)
{
	TDefaultErrorResultInternal<FEpicAccountAuthLoginOptions> LoginOptionsResult = FEpicAccountAuthLoginOptions::Create(LoginParams.CredentialsType, LoginParams.CredentialsId, LoginParams.CredentialsToken, LoginParams.Scopes);
	if (LoginOptionsResult.IsError())
	{
		return MakeFulfilledPromise<TDefaultErrorResult<FAuthLoginEpicAccountImpl>>(MoveTemp(LoginOptionsResult.GetErrorValue())).GetFuture();
	}

	const bool bIsPersistentAuthLogin = LoginParams.CredentialsType == LoginCredentialsType::PersistentAuth;
	const EOS_ELinkAccountFlags LinkAccountFlags = LoginOptionsResult.GetOkValue().GetLinkAccountFlags();

	TPromise<TDefaultErrorResult<FAuthLoginEpicAccountImpl>> Promise;
	TFuture<TDefaultErrorResult<FAuthLoginEpicAccountImpl>> Future = Promise.GetFuture();

	FEpicAccountAuthLoginOptions::FPlatformLoginScope PlatformLoginScope = LoginOptionsResult.GetOkValue().BeginPlatformLogin();

	EOS_Async(EOS_Auth_Login, AuthHandle, MoveTemp(LoginOptionsResult.GetOkValue()),
	[this, bIsPersistentAuthLogin, PlatformUserId = LoginParams.PlatformUserId, LinkAccountFlags, bAutoLinkAccount = LoginParams.bAutoLinkAccount, Promise = MoveTemp(Promise), PlatformLoginScope = MoveTemp(PlatformLoginScope)](const EOS_Auth_LoginCallbackInfo* Data) mutable -> void
	{
		PlatformLoginScope.Reset();

		UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicAccount::LoginEpicAccountImpl] EOS_Auth_Login Result: [%s]", LexToUtf8String(Data->ResultCode));

		if (Data->ResultCode == EOS_EResult::EOS_Success)
		{
			Promise.SetValue(TDefaultErrorResult<FAuthLoginEpicAccountImpl>(FAuthLoginEpicAccountImpl::Result{ Data->LocalUserId }));
		}
		else if (Data->ResultCode == EOS_EResult::EOS_InvalidUser && Data->ContinuanceToken != nullptr)
		{
			if (bAutoLinkAccount)
			{
				EOS_Auth_LinkAccountOptions LinkAccountOptions = {};
				LinkAccountOptions.ApiVersion = 1;
				LinkAccountOptions.ContinuanceToken = Data->ContinuanceToken;
				LinkAccountOptions.LinkAccountFlags = LinkAccountFlags;
				UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_LINKACCOUNT_API_LATEST, 1);

				EOS_Async(EOS_Auth_LinkAccount, AuthHandle, LinkAccountOptions,
				[Promise = MoveTemp(Promise)](const EOS_Auth_LinkAccountCallbackInfo* Data) mutable -> void
				{
					UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicAccount::LoginEpicAccountImpl] EOS_Auth_LinkAccount Result: [%s]", LexToUtf8String(Data->ResultCode));

					if (Data->ResultCode == EOS_EResult::EOS_Success)
					{
						Promise.SetValue(TDefaultErrorResult<FAuthLoginEpicAccountImpl>(FAuthLoginEpicAccountImpl::Result{ Data->LocalUserId }));
					}
					else
					{
						Promise.SetValue(TDefaultErrorResult<FAuthLoginEpicAccountImpl>(Errors::FromEOSResult(Data->ResultCode)));
					}
				});
			}
			else
			{
				UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicAccount::LoginEpicAccountImpl] Saving link account continuance token for manual link account usage.");
				if (FUserScopedData* UserData = GetOrCreateUserScopedData(PlatformUserId))
				{
					UserData->LastLoginContinuationId = FLoginContinuationId(EOnlineServices::EpicAccount, NextLoginContinuationId++);
					UserData->LoginContinuations.Add(FLoginContinuationData{ UserData->LastLoginContinuationId, Data->ContinuanceToken, LinkAccountFlags });
				}
				else
				{
					UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::LoginEpicAccountImpl] Failed to access user scoped data.");
				}

				Promise.SetValue(TDefaultErrorResult<FAuthLoginEpicAccountImpl>(Errors::FromEOSResult(Data->ResultCode)));
			}
		}
		else
		{
			FOnlineError ResolvedError = Errors::FromEOSResult(Data->ResultCode);

			const bool bShouldRemoveCachedToken =
				Data->ResultCode == EOS_EResult::EOS_InvalidAuth ||
				Data->ResultCode == EOS_EResult::EOS_AccessDenied ||
				Data->ResultCode == EOS_EResult::EOS_Auth_InvalidToken;

			// Remove persistent auth credentials when they are found to be invalid.
			if (bIsPersistentAuthLogin && bShouldRemoveCachedToken)
			{
				EOS_Auth_DeletePersistentAuthOptions DeletePersistentAuthOptions = {};
				DeletePersistentAuthOptions.ApiVersion = 2;
				UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_DELETEPERSISTENTAUTH_API_LATEST, 2);

				EOS_Async(EOS_Auth_DeletePersistentAuth, AuthHandle, DeletePersistentAuthOptions,
				[ResolvedError = MoveTemp(ResolvedError), Promise = MoveTemp(Promise)](const EOS_Auth_DeletePersistentAuthCallbackInfo* Data) mutable -> void
				{
					if (Data->ResultCode != EOS_EResult::EOS_Success)
					{
						FOnlineError DeletePersistentAuthError(Errors::FromEOSResult(Data->ResultCode));
						UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::LoginEpicAccountImpl] Failure: DeletePersistentAuthResult %ls", *DeletePersistentAuthError.GetLogString());
					}

					Promise.SetValue(TDefaultErrorResult<FAuthLoginEpicAccountImpl>(MoveTemp(ResolvedError)));
				});
			}
			else
			{
				Promise.SetValue(TDefaultErrorResult<FAuthLoginEpicAccountImpl>(MoveTemp(ResolvedError)));
			}
		}
	});

	return Future;
}

TFuture<TDefaultErrorResult<FAuthLogoutEpicAccountImpl>> FAuthEpicAccount::LogoutEpicAccountImpl(const FAuthLogoutEpicAccountImpl::Params& LogoutParams)
{
	TPromise<TDefaultErrorResult<FAuthLogoutEpicAccountImpl>> Promise;
	TFuture<TDefaultErrorResult<FAuthLogoutEpicAccountImpl>> Future = Promise.GetFuture();

	EOS_Auth_LogoutOptions LogoutOptions = {};
	LogoutOptions.ApiVersion = 1;
	LogoutOptions.LocalUserId = LogoutParams.EpicAccountId;
	UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_LOGOUT_API_LATEST, 1);

	EOS_Async(EOS_Auth_Logout, AuthHandle, LogoutOptions,
	[Promise = MoveTemp(Promise)](const EOS_Auth_LogoutCallbackInfo* Data) mutable -> void
	{
		if (Data->ResultCode == EOS_EResult::EOS_Success)
		{
			UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicAccount::LogoutEpicAccountImpl] EOS_Auth_Logout Result: [%s]", LexToUtf8String(Data->ResultCode));
			Promise.SetValue(TDefaultErrorResult<FAuthLogoutEpicAccountImpl>(FAuthLogoutEpicAccountImpl::Result{}));
		}
		else
		{
			UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicAccount::LogoutEpicAccountImpl] EOS_Auth_Logout Result: [%s]", LexToUtf8String(Data->ResultCode));
			Promise.SetValue(TDefaultErrorResult<FAuthLogoutEpicAccountImpl>(Errors::FromEOSResult(Data->ResultCode)));
		}
	});

	return Future;
}

TDefaultErrorResult<FAuthGetExternalAuthTokenImpl> FAuthEpicAccount::GetExternalAuthTokenImpl(const FAuthGetExternalAuthTokenImpl::Params& Params)
{
	const IConsoleVariable* CVarEnableExternalAuthUserAuthToken = IConsoleManager::Get().FindConsoleVariable(TEXT("Online.EOS.EnableExternalAuthUserAuthToken"));
	if (CVarEnableExternalAuthUserAuthToken && CVarEnableExternalAuthUserAuthToken->GetBool())
	{
		EOS_Auth_CopyUserAuthTokenOptions Options = {};
		Options.ApiVersion = 1;
		UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_COPYUSERAUTHTOKEN_API_LATEST, 1);

		EOS_Auth_Token* Token = nullptr;
		const EOS_EResult Result = EOS_Auth_CopyUserAuthToken(AuthHandle, &Options, Params.EpicAccountId, &Token);
		if (Result == EOS_EResult::EOS_Success)
		{
			ON_SCOPE_EXIT
			{
				EOS_Auth_Token_Release(Token);
			};

			FExternalAuthToken ExternalAuthToken;
			ExternalAuthToken.Type = ExternalLoginType::Epic;
			ExternalAuthToken.Data = UTF8_TO_TCHAR(Token->AccessToken);
			return TDefaultErrorResult<FAuthGetExternalAuthTokenImpl>(FAuthGetExternalAuthTokenImpl::Result{ MoveTemp(ExternalAuthToken) });
		}
		else
		{
			return TDefaultErrorResult<FAuthGetExternalAuthTokenImpl>(Errors::FromEOSResult(Result));
		}
	}
	else
	{
		EOS_Auth_CopyIdTokenOptions Options = {};
		Options.ApiVersion = 1;
		Options.AccountId = Params.EpicAccountId;
		UE_EOS_CHECK_API_MISMATCH(EOS_AUTH_COPYIDTOKEN_API_LATEST, 1);

		EOS_Auth_IdToken* IdToken = nullptr;
		const EOS_EResult Result = EOS_Auth_CopyIdToken(AuthHandle, &Options, &IdToken);
		if (Result == EOS_EResult::EOS_Success)
		{
			ON_SCOPE_EXIT
			{
				EOS_Auth_IdToken_Release(IdToken);
			};

			FExternalAuthToken ExternalAuthToken;
			ExternalAuthToken.Type = ExternalLoginType::EpicIdToken;
			ExternalAuthToken.Data = UTF8_TO_TCHAR(IdToken->JsonWebToken);
			return TDefaultErrorResult<FAuthGetExternalAuthTokenImpl>(FAuthGetExternalAuthTokenImpl::Result{ MoveTemp(ExternalAuthToken) });
		}
		else
		{
			return TDefaultErrorResult<FAuthGetExternalAuthTokenImpl>(Errors::FromEOSResult(Result));
		}
	}
}

const FAccountInfoRegistry& FAuthEpicAccount::GetAccountInfoRegistry() const
{
	return AccountInfoRegistry;
}

FAuthEpicAccount::FUserScopedData* FAuthEpicAccount::GetUserScopedData(FPlatformUserId PlatformUserId)
{
	const int32 UserIndex = FPlatformMisc::GetUserIndexForPlatformUser(PlatformUserId);
	return UserScopedData.IsValidIndex(UserIndex) ? &UserScopedData[UserIndex] : nullptr;
}

const FAuthEpicAccount::FUserScopedData* FAuthEpicAccount::GetUserScopedData(FPlatformUserId PlatformUserId) const
{
	const int32 UserIndex = FPlatformMisc::GetUserIndexForPlatformUser(PlatformUserId);
	return UserScopedData.IsValidIndex(UserIndex) ? &UserScopedData[UserIndex] : nullptr;
}

FAuthEpicAccount::FUserScopedData* FAuthEpicAccount::GetOrCreateUserScopedData(FPlatformUserId PlatformUserId)
{
	const int32 UserIndex = FPlatformMisc::GetUserIndexForPlatformUser(PlatformUserId);
	if (UserIndex == INDEX_NONE)
	{
		return nullptr;
	}

	if (!UserScopedData.IsValidIndex(UserIndex))
	{
		UserScopedData.Insert(UserIndex, FUserScopedData());
	}

	return &UserScopedData[UserIndex];
}

/* UE::Online */ }
