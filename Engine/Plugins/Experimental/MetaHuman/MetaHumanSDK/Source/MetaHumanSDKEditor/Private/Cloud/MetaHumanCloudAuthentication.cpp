// Copyright Epic Games, Inc. AllE Rights Reserved.

#include "Cloud/MetaHumanCloudAuthentication.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "Logging/StructuredLog.h"

#include "EOSShared.h"
#include "eos_auth.h"
#include "eos_sdk.h"
#include "IEOSSDKManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanAuth, Log, All)

namespace UE::MetaHuman::Authentication
{
	using IEOSPlatformHandlePtr = TSharedPtr<class IEOSPlatformHandle>;

	struct FClientState
	{
		EOS_HAuth AuthHandle = nullptr;
		EOS_EpicAccountId EpicAccountId = nullptr;
		IEOSPlatformHandlePtr PlatformHandle = nullptr;
		EEosEnvironmentType EnvironmentType = EEosEnvironmentType::Prod;
		FOnLoginCompleteDelegate OnLoginCompleteDelegate;
		FOnLogoutCompleteDelegate OnLogoutCompleteDelegate;
		TSharedPtr<FClient> OuterClient;
		
		void Init(TSharedRef<FClient> Outer, EEosEnvironmentType EosEnvironmentType, void* InReserved);
		void LoginUsingPersist();
		void LoginUsingAccountPortal();
		void Login(FOnLoginCompleteDelegate&& OnLoginCompleteDelegate);
		void Logout(FOnLogoutCompleteDelegate&& OnLogoutCompleteDelegate);
		bool GetAuthToken(FString& OutAuthToken);
	};
	
	void EOS_CALL LoginCompleteCallbackFn(const EOS_Auth_LoginCallbackInfo* Data)
	{
		FClientState* ClientState = reinterpret_cast<FClientState*>(Data->ClientData);
		if (!ClientState->OuterClient.IsValid())
		{
			return;
		}
		switch (Data->ResultCode)
		{
		case EOS_EResult::EOS_Success:
		{
			const int32_t AccountsCount = EOS_Auth_GetLoggedInAccountsCount(ClientState->AuthHandle);
			for (int32_t AccountIdx = 0; AccountIdx < AccountsCount; ++AccountIdx)
			{
				const EOS_EpicAccountId AccountId = EOS_Auth_GetLoggedInAccountByIndex(ClientState->AuthHandle, AccountIdx);
				EOS_ELoginStatus LoginStatus = EOS_Auth_GetLoginStatus(ClientState->AuthHandle, Data->LocalUserId);
				ClientState->EpicAccountId = AccountId;
			}

			ClientState->OnLoginCompleteDelegate.ExecuteIfBound(ClientState->OuterClient.ToSharedRef());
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
			const FString Code = EOS_EResult_ToString(Data->ResultCode);
			UE_LOGFMT(LogMetaHumanAuth, Display, "Login failed - error code: %s", *Code);
		}
		break;
		}
	}

	void EOS_CALL LoginPersistCompleteCallbackFn(const EOS_Auth_LoginCallbackInfo* Data)
	{
		if (Data->ResultCode != EOS_EResult::EOS_Success)
		{
			FClientState* ClientState = reinterpret_cast<FClientState*>(Data->ClientData);
			ClientState->LoginUsingAccountPortal();
		}
		else
		{
			LoginCompleteCallbackFn(Data);
		}
	}

	void EOS_CALL LogoutCompletedCallbackFn(const EOS_Auth_LogoutCallbackInfo* Data)
	{
		FClientState* ClientState = reinterpret_cast<FClientState*>(Data->ClientData);
		if (!ClientState->OuterClient.IsValid())
		{
			return;
		}

		if (Data->ResultCode == EOS_EResult::EOS_Success)
		{
			// use this to signal that we're no longer logged in
			ClientState->EpicAccountId = nullptr;
			ClientState->OnLogoutCompleteDelegate.ExecuteIfBound(ClientState->OuterClient.ToSharedRef());
		}
	}

	void FClientState::LoginUsingPersist()
	{
		AuthHandle = EOS_Platform_GetAuthInterface(*PlatformHandle);

		EOS_Auth_Credentials Credentials = { 0 };
		Credentials.ApiVersion = EOS_AUTH_CREDENTIALS_API_LATEST;

		Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_PersistentAuth;

		EOS_Auth_LoginOptions LoginOptions = { 0 };
		LoginOptions.ApiVersion = EOS_AUTH_LOGIN_API_LATEST;
		LoginOptions.ScopeFlags = EOS_EAuthScopeFlags::EOS_AS_BasicProfile;
		LoginOptions.Credentials = &Credentials;
		
		EOS_Auth_Login(AuthHandle, &LoginOptions, this, LoginPersistCompleteCallbackFn);
	}

	void FClientState::LoginUsingAccountPortal()
	{
		AuthHandle = EOS_Platform_GetAuthInterface(*PlatformHandle);

		EOS_Auth_Credentials Credentials = { 0 };
		Credentials.ApiVersion = EOS_AUTH_CREDENTIALS_API_LATEST;

		Credentials.Type = EOS_ELoginCredentialType::EOS_LCT_AccountPortal;

		EOS_Auth_LoginOptions LoginOptions = { 0 };
		LoginOptions.ApiVersion = EOS_AUTH_LOGIN_API_LATEST;
		LoginOptions.ScopeFlags = EOS_EAuthScopeFlags::EOS_AS_BasicProfile;
		LoginOptions.Credentials = &Credentials;

		EOS_Auth_Login(AuthHandle, &LoginOptions, this, LoginCompleteCallbackFn);
	}

	void FClientState::Init(TSharedRef<FClient> Outer, EEosEnvironmentType EosEnvironmentType, void* InReservedData)
	{
		// TODO: switch environment?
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

			const FTCHARToUTF8 Utf8ProductId(*ProductId);
			const FTCHARToUTF8 Utf8SandboxId(*SandboxId);
			const FTCHARToUTF8 Utf8ClientId(*ClientId);
			const FTCHARToUTF8 Utf8ClientSecret(*ClientSecret);
			const FTCHARToUTF8 Utf8DeploymentId(*DeploymentId);

			PlatformOptions.ClientCredentials.ClientId = Utf8ClientId.Get();
			PlatformOptions.ClientCredentials.ClientSecret = Utf8ClientSecret.Get();
			PlatformOptions.ProductId = Utf8ProductId.Get();
			PlatformOptions.SandboxId = Utf8SandboxId.Get();
			PlatformOptions.DeploymentId = Utf8DeploymentId.Get();
			PlatformOptions.bIsServer = EOS_FALSE;
			PlatformOptions.Flags = EOS_PF_DISABLE_OVERLAY;
			PlatformOptions.TickBudgetInMilliseconds = 0;
			PlatformOptions.IntegratedPlatformOptionsContainerHandle = nullptr;

			PlatformHandle = SDKManager->CreatePlatform(PlatformOptions);
		}
	}

	void FClientState::Login(FOnLoginCompleteDelegate&& InOnLoginCompleteDelegate)
	{		
		if (PlatformHandle.IsValid())
		{
			OnLoginCompleteDelegate = MoveTemp(InOnLoginCompleteDelegate);
			// always do this first, if it fails we chain to the portal
			LoginUsingPersist();
		}
	}

	void FClientState::Logout(FOnLogoutCompleteDelegate&& InOnLogoutCompleteDelegate)
	{
		if (EpicAccountId != nullptr)
		{
			EOS_Auth_LogoutOptions LogoutOptions = {};
			LogoutOptions.ApiVersion = EOS_AUTH_LOGOUT_API_LATEST;
			LogoutOptions.LocalUserId = EpicAccountId;
			OnLogoutCompleteDelegate = MoveTemp(InOnLogoutCompleteDelegate);
			EOS_Auth_Logout(AuthHandle, &LogoutOptions, reinterpret_cast<void*>(this), LogoutCompletedCallbackFn);
		}
	}

	bool FClientState::GetAuthToken(FString& OutAuthToken)
	{
		if (EpicAccountId == nullptr)
		{
			return false;
		}

		EOS_Auth_Token* UserAuthToken = nullptr;
		EOS_Auth_CopyUserAuthTokenOptions CopyTokenOptions = { 0 };
		CopyTokenOptions.ApiVersion = EOS_AUTH_COPYUSERAUTHTOKEN_API_LATEST;

		if (EOS_Auth_CopyUserAuthToken(AuthHandle, &CopyTokenOptions, EpicAccountId, &UserAuthToken) == EOS_EResult::EOS_Success)
		{
			OutAuthToken = FString(UserAuthToken->AccessToken);
			EOS_Auth_Token_Release(UserAuthToken);
		}
		else
		{
			OutAuthToken.Empty();
		}

		return !OutAuthToken.IsEmpty();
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

	void FClient::LoginAsync(FOnLoginCompleteDelegate&& OnLoginCompleteDelegate)
	{
		ClientState->Login(Forward<FOnLoginCompleteDelegate>(OnLoginCompleteDelegate));
	}

	void FClient::LogoutAsync(FOnLogoutCompleteDelegate &&OnLogoutCompleteDelegate)
	{
		ClientState->Logout(Forward<FOnLogoutCompleteDelegate>(OnLogoutCompleteDelegate));
	}

	bool FClient::GetAuthTokenForLoggedInUser(FString& OutAuthToken)
	{
		return ClientState->GetAuthToken(OutAuthToken);
	}
}
