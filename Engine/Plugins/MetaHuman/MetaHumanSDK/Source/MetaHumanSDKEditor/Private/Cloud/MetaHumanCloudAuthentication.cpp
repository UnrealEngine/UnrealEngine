// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Cloud/MetaHumanCloudAuthentication.h"
#include "MetaHumanCloudAuthenticationInternal.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "Logging/StructuredLog.h"
#include "Misc/ScopeLock.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"

#include "EOSShared.h"
#include "eos_auth.h"
#include "eos_sdk.h"
#include "eos_connect.h"
#include "eos_userinfo.h"
#include "IEOSSDKManager.h"

#define USE_EOS_LOGGED_IN_CHECK 1
DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanAuth, Log, All)

namespace UE::MetaHuman::Authentication
{
	using IEOSPlatformHandlePtr = TSharedPtr<class IEOSPlatformHandle>;

	struct FCallbackContext;
	struct FClientState
	{
		mutable FCriticalSection StateLock;
		EOS_HAuth AuthHandle = nullptr;
		EOS_HUserInfo UserInfoHandle = nullptr;
		EOS_EpicAccountId EpicAccountId = nullptr;
		EOS_ProductUserId ProductUserId = nullptr;
		IEOSPlatformHandlePtr PlatformHandle = nullptr;
		EEosEnvironmentType EnvironmentType = EEosEnvironmentType::Prod;
		TSharedPtr<FClient> OuterClient;
		uint64_t LoginFlags = 0;
		EOS_NotificationId ConnectAuthExpirationNotificationId = EOS_INVALID_NOTIFICATIONID;
		bool bIsShutDown = false;
		// Only persistent auth and account portal logins use the refresh token stored in the user's keychain;
		// exchange code (TDS) and password logins must not delete it on logout, or the user's saved login is lost.
		// Taken from the login that established the current Auth session, see FCallbackContext.
		bool bDeletePersistentAuthOnLogout = true;

		void Init(TSharedRef<FClient> Outer, EEosEnvironmentType EosEnvironmentType, void* InReserved);
		void LoginUsingPersist(TUniquePtr<FCallbackContext> CallbackContext);
		void LoginUsingAccountPortal(TUniquePtr<FCallbackContext> CallbackContext);
		void ConnectLogin(TUniquePtr<FCallbackContext> CallbackContext);
		void RegisterConnectAuthExpiration(EOS_HConnect ConnectHandle);
		void UnregisterConnectAuthExpiration();
		void SetProductUserId(EOS_ProductUserId InProductUserId);
		void Shutdown();
		void Login(FOnLoginCompleteDelegate&& OnLoginCompleteDelegate, FOnLoginFailedDelegate&& OnLoginFailedDelegate);
		void Logout(FOnLogoutCompleteDelegate&& OnLogoutCompleteDelegate);
		bool TrySetAuthHeaderForUser(TSharedRef<IHttpRequest> Request);
		void CheckIfLoggedInAsync(FOnCheckLoggedInCompletedDelegate&& OnCheckLoggedInCompletedDelegate);
		FString GetLoggedInAccountId() const
		{
			// Login and logout callbacks update the ID under the lock
			EOS_EpicAccountId AccountId = nullptr;
			{
				FScopeLock Lock(&StateLock);
				AccountId = EpicAccountId;
			}

			char AccountIdBuffer[EOS_EPICACCOUNTID_MAX_LENGTH + 1] = {};
			int32 AccountIdBufferLength = sizeof(AccountIdBuffer);
			EOS_EpicAccountId_ToString(AccountId, AccountIdBuffer, &AccountIdBufferLength);
			AccountIdBuffer[AccountIdBufferLength - 1] = 0;
			return ANSI_TO_TCHAR(AccountIdBuffer);
		}
		FString GetLoggedInUserName()
		{
			if (AuthHandle == nullptr)
			{
				return {};
			}
			if (UserInfoHandle == nullptr)
			{
				UserInfoHandle = EOS_Platform_GetUserInfoInterface(*PlatformHandle);
				check(UserInfoHandle != nullptr);
			}
			 
			EOS_UserInfo_CopyBestDisplayNameWithPlatformOptions Options = {};
			Options.ApiVersion = EOS_USERINFO_COPYBESTDISPLAYNAMEWITHPLATFORM_API_LATEST;
			Options.LocalUserId = EpicAccountId;
			Options.TargetUserId = EpicAccountId;
			Options.TargetPlatformType = EOS_OPT_Epic;
			EOS_UserInfo_BestDisplayName* BestDisplayName;
			EOS_EResult Result = EOS_UserInfo_CopyBestDisplayNameWithPlatform(UserInfoHandle, &Options, &BestDisplayName);
			FString DisplayNameString;
			if (Result == EOS_EResult::EOS_Success)
			{
				DisplayNameString = BestDisplayName->DisplayName;
				EOS_UserInfo_BestDisplayName_Release(BestDisplayName);
			}
			return DisplayNameString;
		}
		bool CheckedGetAuthHandle()
		{
			if (!PlatformHandle.IsValid())
			{
				return false;
			}
			AuthHandle = EOS_Platform_GetAuthInterface(*PlatformHandle);
			return true;
		}
	};

	struct FCallbackContext
	{
		FClientState* ClientState = nullptr;
		FOnLoginCompleteDelegate OnLoginCompleteDelegate;
		FOnLoginFailedDelegate OnLoginFailedDelegate;
		FOnLogoutCompleteDelegate OnLogoutCompleteDelegate;
		// Applied to the client state only once the login succeeds, so a failed attempt can't change the
		// policy for a session established by different credentials
		bool bDeletePersistentAuthOnLogout = true;

		// The context is owned by a TUniquePtr until it is passed to an EOS call as ClientData (Release), and
		// owned again by the EOS callback that receives it (Take), so every path that doesn't hand it on deletes it
		static TUniquePtr<FCallbackContext> Create(FClientState* InClientState)
		{
			TUniquePtr<FCallbackContext> CallbackContext = MakeUnique<FCallbackContext>();
			CallbackContext->ClientState = InClientState;
			return CallbackContext;
		}

		template<typename TEOSCallbackInfo>
		static TUniquePtr<FCallbackContext> Take(const TEOSCallbackInfo* Data)
		{
			return TUniquePtr<FCallbackContext>(Get(Data));
		}

		// Access without taking ownership
		template<typename TEOSCallbackInfo>
		static FCallbackContext* Get(const TEOSCallbackInfo* Data)
		{
			return reinterpret_cast<FCallbackContext*>(Data->ClientData);
		}
	};

	void EOS_CALL CreateUserCallbackInfo(const EOS_Connect_CreateUserCallbackInfo* Info)
	{
		TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Take(Info);
		FClientState* ClientState = CallbackContext->ClientState;
		check(ClientState);
		if (ClientState && ClientState->OuterClient.IsValid())
		{
			if (Info->ResultCode == EOS_EResult::EOS_Success)
			{
				ClientState->SetProductUserId(Info->LocalUserId);
				CallbackContext->OnLoginCompleteDelegate.ExecuteIfBound(ClientState->OuterClient.ToSharedRef());
			}
			else
			{
				CallbackContext->OnLoginFailedDelegate.ExecuteIfBound();
			}
		}
	}

	void EOS_CALL ConnectLoginCallbackFn(const EOS_Connect_LoginCallbackInfo* Info)
	{
		TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Take(Info);
		FClientState* ClientState = CallbackContext->ClientState;
		check(ClientState);
		if (ClientState && ClientState->OuterClient.IsValid())
		{
			if (Info->ResultCode == EOS_EResult::EOS_Success)
			{
				ClientState->SetProductUserId(Info->LocalUserId);
				CallbackContext->OnLoginCompleteDelegate.ExecuteIfBound(ClientState->OuterClient.ToSharedRef());
			}
			else if (Info->ResultCode == EOS_EResult::EOS_InvalidUser)
			{
				EOS_Connect_CreateUserOptions Options = { };
				Options.ApiVersion = EOS_CONNECT_CREATEDEVICEID_API_LATEST;
				Options.ContinuanceToken = Info->ContinuanceToken;

				EOS_HConnect ConnectHandle = EOS_Platform_GetConnectInterface(*ClientState->PlatformHandle);
				EOS_Connect_CreateUser(ConnectHandle, &Options, CallbackContext.Release(), CreateUserCallbackInfo);
			}
			else
			{
				const FString Code = EOS_EResult_ToString(Info->ResultCode);
				UE_LOGFMT(LogMetaHumanAuth, Display, "Connect login failed - error code: {ResultCode}", *Code);
				CallbackContext->OnLoginFailedDelegate.ExecuteIfBound();
			}
		}
	}

	void EOS_CALL LoginCompleteCallbackFn(const EOS_Auth_LoginCallbackInfo* Info)
	{
		TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Take(Info);
		FClientState* ClientState = CallbackContext->ClientState;
		check(ClientState);
		if (ClientState && ClientState->OuterClient.IsValid())
		{
			const EOS_EResult ResultCode = Info->ResultCode;
			switch (ResultCode)
			{
			case EOS_EResult::EOS_Success:
			{
				{
					FScopeLock Lock(&ClientState->StateLock);
					const int32_t AccountsCount = EOS_Auth_GetLoggedInAccountsCount(ClientState->AuthHandle);
					for (int32_t AccountIdx = 0; AccountIdx < AccountsCount; ++AccountIdx)
					{
						const EOS_EpicAccountId AccountId = EOS_Auth_GetLoggedInAccountByIndex(ClientState->AuthHandle, AccountIdx);
						EOS_ELoginStatus LoginStatus = EOS_Auth_GetLoginStatus(ClientState->AuthHandle, Info->LocalUserId);
						ClientState->EpicAccountId = AccountId;
					}
					ClientState->bDeletePersistentAuthOnLogout = CallbackContext->bDeletePersistentAuthOnLogout;
				}

				UE_LOGFMT(LogMetaHumanAuth, Display, "User name is {BestUserName}", ClientState->GetLoggedInUserName());

				// Perform a "Connect" login to ensure a ProductUserID exists on the EOS back end for this user
				ClientState->ConnectLogin(MoveTemp(CallbackContext));
			}
			break;
			case EOS_EResult::EOS_Auth_PinGrantCode:
			{
				UE_LOGFMT(LogMetaHumanAuth, Warning, "Login pin grant code");
			}
			break;
			case EOS_EResult::EOS_Auth_MFARequired:
			{
				UE_LOGFMT(LogMetaHumanAuth, Display, "Login MFA required");
			}
			break;
			case EOS_EResult::EOS_InvalidUser:
			{
				UE_LOGFMT(LogMetaHumanAuth, Display, "Invalid user");
			}
			break;
			case EOS_EResult::EOS_Auth_AccountFeatureRestricted:
			{
				UE_LOGFMT(LogMetaHumanAuth, Display, "Login failed, account is restricted");
			}
			break;
			default:
			{
				const FString Code = EOS_EResult_ToString(Info->ResultCode);
				UE_LOGFMT(LogMetaHumanAuth, Display, "Login failed - error code: {ResultCode}", *Code);
			}
			break;
			}

			if (Info->ResultCode != EOS_EResult::EOS_Success)
			{
				CallbackContext->OnLoginFailedDelegate.ExecuteIfBound();
			}
		}
	}

	void EOS_CALL LoginPersistCompleteCallbackFn(const EOS_Auth_LoginCallbackInfo* Data)
	{
		FCallbackContext* CallbackContext = FCallbackContext::Get(Data);

		static bool bCanUsePortalAccountFallback = !FParse::Param(FCommandLine::Get(), TEXT("NoMetaHumanAccountPortalLoginFallback"));

		if (Data->ResultCode != EOS_EResult::EOS_Success && ((CallbackContext->ClientState->LoginFlags & EOS_LF_NO_USER_INTERFACE) != EOS_LF_NO_USER_INTERFACE) && bCanUsePortalAccountFallback)
		{
			CallbackContext->ClientState->LoginUsingAccountPortal(FCallbackContext::Take(Data));
		}
		else
		{
			LoginCompleteCallbackFn(Data);
		}
	}

	void EOS_CALL LogoutCompletedCallbackFn(const EOS_Auth_LogoutCallbackInfo* Data)
	{
		TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Take(Data);

		FClientState* ClientState = CallbackContext->ClientState;
		check(ClientState);
		if (ClientState && ClientState->OuterClient.IsValid())
		{
			if (Data->ResultCode == EOS_EResult::EOS_Success)
			{
				FScopeLock Lock(&ClientState->StateLock);
				// use this to signal that we're no longer logged in
				ClientState->EpicAccountId = nullptr;
			}
			else
			{
				const FString Code = EOS_EResult_ToString(Data->ResultCode);
				UE_LOGFMT(LogMetaHumanAuth, Warning, "Logout failed - error code: {ResultCode}", *Code);
			}

			// Complete on failure too, callers track an in-progress auth operation until this fires.
			// Whether the user is still logged in can be checked with GetLoggedInAccountId.
			CallbackContext->OnLogoutCompleteDelegate.ExecuteIfBound(ClientState->OuterClient.ToSharedRef());
		}
	}

	void EOS_CALL ConnectLogoutCompletedCallbackFn(const EOS_Connect_LogoutCallbackInfo* Data)
	{
		if (Data->ResultCode != EOS_EResult::EOS_Success)
		{
			const FString Code = EOS_EResult_ToString(Data->ResultCode);
			UE_LOGFMT(LogMetaHumanAuth, Display, "Connect logout failed - error code: {ResultCode}", *Code);
		}
	}

	void EOS_CALL DeletePersistentAuthCompletedCallbackFn(const EOS_Auth_DeletePersistentAuthCallbackInfo*)
	{
		/* NOP but we need the callback for the EOS function to succeed */
	}

	void EOS_CALL ConnectAuthExpirationCallbackFn(const EOS_Connect_AuthExpirationCallbackInfo*)
	{
		// Intentionally not refreshed: the Connect login only ensures a ProductUserID exists on the EOS back end,
		// MetaHuman service requests authenticate with the Epic account (Auth) token, which EOS refreshes itself
		UE_LOGFMT(LogMetaHumanAuth, Display, "Connect authentication is about to expire, it is not used by MetaHuman services so it is not refreshed");
	}

	void FClientState::RegisterConnectAuthExpiration(EOS_HConnect ConnectHandle)
	{
		if (ConnectAuthExpirationNotificationId == EOS_INVALID_NOTIFICATIONID && !bIsShutDown)
		{
			EOS_Connect_AddNotifyAuthExpirationOptions Options = {};
			Options.ApiVersion = EOS_CONNECT_ADDNOTIFYAUTHEXPIRATION_API_LATEST;
			ConnectAuthExpirationNotificationId = EOS_Connect_AddNotifyAuthExpiration(ConnectHandle, &Options, this, ConnectAuthExpirationCallbackFn);
		}
	}

	void FClientState::UnregisterConnectAuthExpiration()
	{
		if (ConnectAuthExpirationNotificationId != EOS_INVALID_NOTIFICATIONID && PlatformHandle.IsValid())
		{
			EOS_HConnect ConnectHandle = EOS_Platform_GetConnectInterface(*PlatformHandle);
			EOS_Connect_RemoveNotifyAuthExpiration(ConnectHandle, ConnectAuthExpirationNotificationId);
		}
		ConnectAuthExpirationNotificationId = EOS_INVALID_NOTIFICATIONID;
	}

	void FClientState::SetProductUserId(EOS_ProductUserId InProductUserId)
	{
		FScopeLock Lock(&StateLock);
		ProductUserId = InProductUserId;
	}

	void FClientState::Shutdown()
	{
		{
			FScopeLock Lock(&StateLock);
			// A login still in flight must not start a Connect session or register notifications on a client that is being released
			bIsShutDown = true;
		}
		UnregisterConnectAuthExpiration();
	}

	void FClientState::ConnectLogin(TUniquePtr<FCallbackContext> CallbackContext)
	{
		FString UserAuthToken;
		{
			FScopeLock Lock(&StateLock);
			// A login still in flight at shutdown must not start a Connect session; nobody waits for it anymore
			if (bIsShutDown)
			{
				return;
			}

			EOS_Auth_Token* UserAuthTokenPtr = nullptr;
			EOS_Auth_CopyUserAuthTokenOptions CopyTokenOptions = { 0 };
			CopyTokenOptions.ApiVersion = EOS_AUTH_COPYUSERAUTHTOKEN_API_LATEST;
			if (EpicAccountId != nullptr && EOS_Auth_CopyUserAuthToken(AuthHandle, &CopyTokenOptions, EpicAccountId, &UserAuthTokenPtr) == EOS_EResult::EOS_Success)
			{
				UserAuthToken = UserAuthTokenPtr->AccessToken;
				EOS_Auth_Token_Release(UserAuthTokenPtr);
			}
		}

		if (UserAuthToken.IsEmpty())
		{
			// Callers track an in-progress auth operation until the login completes, so it still has to fail
			UE_LOGFMT(LogMetaHumanAuth, Warning, "Connect login could not be started after Auth login succeeded");
			CallbackContext->OnLoginFailedDelegate.ExecuteIfBound();
			return;
		}

		const auto Utf8UserAuthToken = StringCast<UTF8CHAR>(*UserAuthToken);

		EOS_Connect_Credentials Credentials = {};
		Credentials.ApiVersion = EOS_CONNECT_CREDENTIALS_API_LATEST;
		Credentials.Token = reinterpret_cast<const char*>(Utf8UserAuthToken.Get());
		Credentials.Type = EOS_EExternalCredentialType::EOS_ECT_EPIC;
		EOS_Connect_LoginOptions LoginOptions = {};
		LoginOptions.ApiVersion = EOS_CONNECT_LOGIN_API_LATEST;
		LoginOptions.Credentials = &Credentials;
		LoginOptions.UserLoginInfo = nullptr;

		EOS_HConnect ConnectHandle = EOS_Platform_GetConnectInterface(*PlatformHandle);
		// Must be registered before the login completes, EOS warns on a successful Connect login without it
		RegisterConnectAuthExpiration(ConnectHandle);
		EOS_Connect_Login(ConnectHandle, &LoginOptions, CallbackContext.Release(), ConnectLoginCallbackFn);
	}

	static TAutoConsoleVariable<FString> CVarMhCloudUserEmail(
		TEXT("MetaHuman.Cloud.Config.UserEmail"),
		{},
		TEXT("User email for login to MH Cloud, requires that MetaHuman.Cloud.Config.Password is also set"),
		ECVF_Default
	);

	static TAutoConsoleVariable<FString> CVarMhCloudPassword(
		TEXT("MetaHuman.Cloud.Config.Password"),
		{},
		TEXT("Password for login to MH Cloud, requires that MetaHuman.Cloud.Config.UserEmail is also set"),
		ECVF_Default
	);

	static TAutoConsoleVariable<FString> CVarMhCloudExchangeCode(
		TEXT("MetaHuman.Cloud.Config.ExchangeCode"),
		{},
		TEXT("Exchange code to use for login to MH Cloud"),
		ECVF_Default
	);

	void FClientState::LoginUsingPersist(TUniquePtr<FCallbackContext> CallbackContext)
	{
		if (!CheckedGetAuthHandle())
		{
			CallbackContext->OnLoginFailedDelegate.ExecuteIfBound();
			return;
		}

		EOS_Auth_Credentials Credentials = { 0 };
		Credentials.ApiVersion = EOS_AUTH_CREDENTIALS_API_LATEST;

		const FString UserEmail = CVarMhCloudUserEmail.GetValueOnAnyThread();
		const FString Password = CVarMhCloudPassword.GetValueOnAnyThread();
		const FString ExchangeCode = CVarMhCloudExchangeCode.GetValueOnAnyThread();

		const auto Utf8UserEmail = StringCast<UTF8CHAR>(*UserEmail);
		const auto Utf8Password = StringCast<UTF8CHAR>(*Password);
		const auto Utf8ExchangeCode = StringCast<UTF8CHAR>(*ExchangeCode);

		if (!UserEmail.IsEmpty() && !Password.IsEmpty())
		{
			UE_LOGFMT(LogMetaHumanAuth, Display, "Logging in user from set CVars");
			Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_Password;
			Credentials.Id = reinterpret_cast<const char*>(Utf8UserEmail.Get());
			Credentials.Token = reinterpret_cast<const char*>(Utf8Password.Get());
			CallbackContext->bDeletePersistentAuthOnLogout = false;
		}
		else if (!ExchangeCode.IsEmpty())
		{
			UE_LOGFMT(LogMetaHumanAuth, Display, "Logging in user from exchange code");
			Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_ExchangeCode;
			Credentials.Id = nullptr;
			Credentials.Token = reinterpret_cast<const char*>(Utf8ExchangeCode.Get());
			CallbackContext->bDeletePersistentAuthOnLogout = false;
		}
		else
		{
			Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_PersistentAuth;
			CallbackContext->bDeletePersistentAuthOnLogout = true;
		}

		EOS_Auth_LoginOptions LoginOptions = { 0 };
		LoginOptions.ApiVersion = EOS_AUTH_LOGIN_API_LATEST;
		LoginOptions.ScopeFlags = EOS_EAuthScopeFlags::EOS_AS_BasicProfile;
		LoginOptions.Credentials = &Credentials;
		LoginFlags = 0;

		EOS_Auth_Login(AuthHandle, &LoginOptions, CallbackContext.Release(), LoginPersistCompleteCallbackFn);
	}

	void FClientState::LoginUsingAccountPortal(TUniquePtr<FCallbackContext> CallbackContext)
	{
		if (!CheckedGetAuthHandle())
		{
			CallbackContext->OnLoginFailedDelegate.ExecuteIfBound();
			return;
		}

		EOS_Auth_Credentials Credentials = { 0 };
		Credentials.ApiVersion = EOS_AUTH_CREDENTIALS_API_LATEST;

		Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_AccountPortal;
		CallbackContext->bDeletePersistentAuthOnLogout = true;

		EOS_Auth_LoginOptions LoginOptions = { 0 };
		LoginOptions.ApiVersion = EOS_AUTH_LOGIN_API_LATEST;
		LoginOptions.ScopeFlags = EOS_EAuthScopeFlags::EOS_AS_BasicProfile;
		LoginOptions.Credentials = &Credentials;
		LoginFlags = 0;

		EOS_Auth_Login(AuthHandle, &LoginOptions, CallbackContext.Release(), LoginCompleteCallbackFn);
	}

	struct FEosEnvironmentInitializationParams
	{
		FString ProductId;
		FString SandboxId;
		FString ClientId;
		FString ClientSecret;
		FString DeploymentId;
		void* ReservedData;
	};

	void FClientState::Init(TSharedRef<FClient> Outer, EEosEnvironmentType EosEnvironmentType, void* InReservedData)
	{
		EnvironmentType = EosEnvironmentType;
		OuterClient = Outer;

		IEOSSDKManager* SDKManager = IEOSSDKManager::Get();
		if (SDKManager && SDKManager->IsInitialized())
		{
			EOS_Platform_Options PlatformOptions = {};
			PlatformOptions.ApiVersion = EOS_PLATFORM_OPTIONS_API_LATEST;

			const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
			FString ProductId;
			FString SandboxId;
			FString ClientId;
			FString ClientSecret;
			FString DeploymentId;
			switch (EnvironmentType)
			{
			case EEosEnvironmentType::Prod:
			{
				ProductId = Settings->ProdEosConstants.ProductId;
				SandboxId = Settings->ProdEosConstants.SandboxId;
				ClientId = Settings->ProdEosConstants.ClientCredentialsId;
				ClientSecret = Settings->ProdEosConstants.ClientCredentialsSecret;
				DeploymentId = Settings->ProdEosConstants.DeploymentId;
				PlatformOptions.Reserved = nullptr;
			}
			break;
			case EEosEnvironmentType::GameDev:
			{
				ProductId = Settings->GameDevEosConstants.ProductId;
				SandboxId = Settings->GameDevEosConstants.SandboxId;
				ClientId = Settings->GameDevEosConstants.ClientCredentialsId;
				ClientSecret = Settings->GameDevEosConstants.ClientCredentialsSecret;
				DeploymentId = Settings->GameDevEosConstants.DeploymentId;
				PlatformOptions.Reserved = InReservedData;
			}
			break;
			default:;
			}

			const auto Utf8ProductId = StringCast<UTF8CHAR>(*ProductId);
			const auto Utf8SandboxId = StringCast<UTF8CHAR>(*SandboxId);
			const auto Utf8ClientId = StringCast<UTF8CHAR>(*ClientId);
			const auto Utf8ClientSecret = StringCast<UTF8CHAR>(*ClientSecret);
			const auto Utf8DeploymentId = StringCast<UTF8CHAR>(*DeploymentId);

			PlatformOptions.ClientCredentials.ClientId = reinterpret_cast<const char*>(Utf8ClientId.Get());
			PlatformOptions.ClientCredentials.ClientSecret = reinterpret_cast<const char*>(Utf8ClientSecret.Get());
			PlatformOptions.ProductId = reinterpret_cast<const char*>(Utf8ProductId.Get());
			PlatformOptions.SandboxId = reinterpret_cast<const char*>(Utf8SandboxId.Get());
			PlatformOptions.DeploymentId = reinterpret_cast<const char*>(Utf8DeploymentId.Get());
			PlatformOptions.bIsServer = EOS_FALSE;
			PlatformOptions.Flags = EOS_PF_DISABLE_OVERLAY;
			PlatformOptions.TickBudgetInMilliseconds = 0;
			PlatformOptions.IntegratedPlatformOptionsContainerHandle = nullptr;

			PlatformHandle = SDKManager->CreatePlatform(PlatformOptions);
		}
	}

	void FClientState::Login(FOnLoginCompleteDelegate&& InOnLoginCompleteDelegate, FOnLoginFailedDelegate&& InOnLoginFailedDelegate)
	{		
		if (PlatformHandle.IsValid())
		{
			TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Create(this);
			CallbackContext->OnLoginCompleteDelegate = MoveTemp(InOnLoginCompleteDelegate);
			CallbackContext->OnLoginFailedDelegate = MoveTemp(InOnLoginFailedDelegate);
			// always do this first, if it fails we chain to the portal
			LoginUsingPersist(MoveTemp(CallbackContext));
		}
		else
		{
			// No EOS platform (e.g. the SDK failed to initialize), fail right away so callers don't wait on a callback that never comes
			InOnLoginFailedDelegate.ExecuteIfBound();
		}
	}

	void FClientState::Logout(FOnLogoutCompleteDelegate&& InOnLogoutCompleteDelegate)
	{
		if (PlatformHandle.IsValid() && EpicAccountId != nullptr)
		{
			UnregisterConnectAuthExpiration();

			EOS_ProductUserId ProductUserIdToLogout = nullptr;
			{
				FScopeLock Lock(&StateLock);
				ProductUserIdToLogout = ProductUserId;
				ProductUserId = nullptr;
			}

			if (ProductUserIdToLogout != nullptr)
			{
				EOS_Connect_LogoutOptions ConnectLogoutOptions = {};
				ConnectLogoutOptions.ApiVersion = EOS_CONNECT_LOGOUT_API_LATEST;
				ConnectLogoutOptions.LocalUserId = ProductUserIdToLogout;

				EOS_HConnect ConnectHandle = EOS_Platform_GetConnectInterface(*PlatformHandle);
				EOS_Connect_Logout(ConnectHandle, &ConnectLogoutOptions, this, ConnectLogoutCompletedCallbackFn);
			}

			// If we've just logged in with Persistent Auth
			EOS_Auth_LogoutOptions LogoutOptions = {};
			LogoutOptions.ApiVersion = EOS_AUTH_LOGOUT_API_LATEST;
			LogoutOptions.LocalUserId = EpicAccountId;

			TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Create(this);
			CallbackContext->OnLogoutCompleteDelegate = MoveTemp(InOnLogoutCompleteDelegate);
			EOS_Auth_Logout(AuthHandle, &LogoutOptions, CallbackContext.Release(), LogoutCompletedCallbackFn);

			// And if we've also logged in with account portal (we need both to properly clean things up)
			if (bDeletePersistentAuthOnLogout)
			{
				EOS_Auth_DeletePersistentAuthOptions LogoutPersistentOptions = {};
				LogoutPersistentOptions.ApiVersion = EOS_AUTH_DELETEPERSISTENTAUTH_API_LATEST;
				EOS_Auth_DeletePersistentAuth(AuthHandle, &LogoutPersistentOptions, this, DeletePersistentAuthCompletedCallbackFn);
			}
		}
		else if (OuterClient.IsValid())
		{
			// Nothing to log out, complete right away so callers don't wait on a callback that never comes
			InOnLogoutCompleteDelegate.ExecuteIfBound(OuterClient.ToSharedRef());
		}
	}

	bool FClientState::TrySetAuthHeaderForUser(TSharedRef<IHttpRequest> Request)
	{
		bool bWasSet = false;
		// we need to lock this entire call so that we don't clash with logouts
		FScopeLock Lock(&StateLock);
		if (EpicAccountId != nullptr)
		{
			EOS_Auth_Token* UserAuthTokenPtr = nullptr;
			EOS_Auth_CopyUserAuthTokenOptions CopyTokenOptions = { 0 };
			CopyTokenOptions.ApiVersion = EOS_AUTH_COPYUSERAUTHTOKEN_API_LATEST;

			FString UserAuthToken;
			if (EOS_Auth_CopyUserAuthToken(AuthHandle, &CopyTokenOptions, EpicAccountId, &UserAuthTokenPtr) == EOS_EResult::EOS_Success)
			{
				UserAuthToken = UserAuthTokenPtr->AccessToken;
				EOS_Auth_Token_Release(UserAuthTokenPtr);
			}
			
			if (!UserAuthToken.IsEmpty())
			{
				Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + UserAuthToken);
				bWasSet = true;
			}
		}
		return bWasSet;
	}

	void FClientState::CheckIfLoggedInAsync(FOnCheckLoggedInCompletedDelegate&& OnCheckLoggedInCompletedDelegate)
	{
#if USE_EOS_LOGGED_IN_CHECK
		if (CheckedGetAuthHandle() && EOS_Auth_GetLoggedInAccountsCount(AuthHandle) == 0)
		{
			EOS_Auth_Credentials Credentials = { 0 };
			Credentials.ApiVersion = EOS_AUTH_CREDENTIALS_API_LATEST;
			Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_PersistentAuth;
			
			EOS_Auth_LoginOptions LoginOptions = { 0 };
			LoginOptions.ApiVersion = EOS_AUTH_LOGIN_API_LATEST;
			LoginOptions.ScopeFlags = EOS_EAuthScopeFlags::EOS_AS_BasicProfile;
			// don't trigger a UI flow if persistent log-in doesn't work
			LoginOptions.LoginFlags = LoginFlags = EOS_LF_NO_USER_INTERFACE;
			LoginOptions.Credentials = &Credentials;

			TUniquePtr<FCallbackContext> CallbackContext = FCallbackContext::Create(this);
			CallbackContext->OnLoginCompleteDelegate = FOnLoginCompleteDelegate::CreateLambda([OnCheckLoggedInCompletedDelegate](TSharedRef<FClient> Client)
				{
					OnCheckLoggedInCompletedDelegate.ExecuteIfBound(true, Client->GetLoggedInAccountId(), Client->GetLoggedInAccountUserName());
				});
			CallbackContext->OnLoginFailedDelegate = FOnLoginFailedDelegate::CreateLambda([OnCheckLoggedInCompletedDelegate]()
				{
					OnCheckLoggedInCompletedDelegate.ExecuteIfBound(false, {}, {});
				});
			EOS_Auth_Login(AuthHandle, &LoginOptions, CallbackContext.Release(), LoginPersistCompleteCallbackFn);
		}
		else
		{
			// note that if the auth handle is 0 the account ID is just an empty string
			OnCheckLoggedInCompletedDelegate.ExecuteIfBound(AuthHandle != nullptr, GetLoggedInAccountId(), GetLoggedInUserName());
		}
#else
		OnCheckLoggedInCompletedDelegate.ExecuteIfBound(CheckedGetAuthHandle() && EOS_Auth_GetLoggedInAccountsCount(AuthHandle) > 0);
#endif // USE_EOS_LOGGED_IN_CHECK
	}

	FClient::FClient(FPrivateToken)
	{
		ClientState = MakePimpl<FClientState>();
	}

	TSharedRef<FClient> FClient::CreateClient(EEosEnvironmentType EnvironmentType, void* InReserved)
	{
		TSharedRef<FClient> Client = MakeShared<FClient>(FClient::FPrivateToken());
		Client->ClientState->Init(Client, EnvironmentType, InReserved);
		return Client;
	}

	void FClient::HasLoggedInUser(FOnCheckLoggedInCompletedDelegate&& OnCheckLoggedInCompletedDelegate)
	{
		return ClientState->CheckIfLoggedInAsync(Forward<FOnCheckLoggedInCompletedDelegate>(OnCheckLoggedInCompletedDelegate));
	}

	void FClient::LoginAsync(FOnLoginCompleteDelegate&& OnLoginCompleteDelegate, FOnLoginFailedDelegate&& OnLoginFailedDelegate)
	{
		ClientState->Login(Forward<FOnLoginCompleteDelegate>(OnLoginCompleteDelegate), Forward<FOnLoginFailedDelegate>(OnLoginFailedDelegate));
	}

	void FClient::LogoutAsync(FOnLogoutCompleteDelegate &&OnLogoutCompleteDelegate)
	{
		ClientState->Logout(Forward<FOnLogoutCompleteDelegate>(OnLogoutCompleteDelegate));
	}

	bool FClient::SetAuthHeaderForUserBlocking(TSharedRef<IHttpRequest> Request)
	{
		return ClientState->TrySetAuthHeaderForUser(Request);
	}

	FString FClient::GetLoggedInAccountId() const
	{
		return ClientState->GetLoggedInAccountId();
	}

	FString FClient::GetLoggedInAccountUserName() const
	{
		return ClientState->GetLoggedInUserName();
	}

	void FClient::Tick()
	{
		check(ClientState->PlatformHandle);
		ClientState->PlatformHandle->Tick();
	}

	void FClient::Shutdown()
	{
		ClientState->Shutdown();
	}
}
