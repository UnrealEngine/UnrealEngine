// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/AuthEpicGame.h"

#include "Algo/Find.h"
#include "Algo/RemoveIf.h"
#include "EOSShared.h"
#include "IEOSSDKManager.h"
#include "Online/OnlineIdEpicGame.h"
#include "Online/OnlineErrorEpicCommon.h"
#include "Online/OnlineServicesEpicGame.h"
#include "Online/OnlineUtils.h"
#include "Online/OnlineUtilsCommon.h"

#include "eos_sdk.h"
#include "eos_connect.h"

namespace UE::Online {

struct FAuthEpicGameLoginConfig
{
	bool bAutoCreateAccount = true;
};

struct FAuthEpicGameLoginRecoveryConfig
{
	float Interval = 30.f;
	float Jitter = 5.f;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FAuthEpicGameLoginConfig)
	ONLINE_STRUCT_FIELD(FAuthEpicGameLoginConfig, bAutoCreateAccount)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthEpicGameLoginRecoveryConfig)
	ONLINE_STRUCT_FIELD(FAuthEpicGameLoginRecoveryConfig, Interval),
	ONLINE_STRUCT_FIELD(FAuthEpicGameLoginRecoveryConfig, Jitter)
END_ONLINE_STRUCT_META()

/* Meta*/ }

namespace {

static const FString AccountInfoKey = TEXT("AccountInfo");
static const FString ContinuanceTokenKey = TEXT("ContinuanceToken");

/* anonymous */ }

enum class EEOSConnectTranslationFlags : uint8
{
	None = 0,
	DisplayName = 1 << 0,
};
ENUM_CLASS_FLAGS(EEOSConnectTranslationFlags);

struct FEOSConnectTranslationTraits
{
	EOS_EExternalCredentialType Type;
	EEOSConnectTranslationFlags Flags;
};

class FEpicGameConnectLoginOptions : public EOS_Connect_LoginOptions
{
public:
	FEpicGameConnectLoginOptions(const FEpicGameConnectLoginOptions&) = delete;
	FEpicGameConnectLoginOptions& operator=(const FEpicGameConnectLoginOptions&) = delete;
	FEpicGameConnectLoginOptions(FEpicGameConnectLoginOptions&&);
	FEpicGameConnectLoginOptions& operator=(FEpicGameConnectLoginOptions&&);
	virtual ~FEpicGameConnectLoginOptions() = default;

	static TDefaultErrorResultInternal<FEpicGameConnectLoginOptions> Create(FPlatformUserId PlatformUserId, const FExternalAuthToken& ExternalAuthToken);
private:
	FEpicGameConnectLoginOptions();

	static const FEOSConnectTranslationTraits* GetConnectTranslationTraits(FName ExternalLoginType);

	EOS_Connect_Credentials CredentialsData;
	EOS_Connect_UserLoginInfo UserLoginInfoData;
	char DisplayNameUtf8[EOS_CONNECT_USERLOGININFO_DISPLAYNAME_MAX_LENGTH + 1] = {};
	TArray<char> ExternalAuthTokenUtf8;
};

const FEOSConnectTranslationTraits* FEpicGameConnectLoginOptions::GetConnectTranslationTraits(FName ExternalLoginType)
{
	static const TMap<FName, FEOSConnectTranslationTraits> SupportedLoginTranslatorTraits = {
		{ ExternalLoginType::Epic, { EOS_EExternalCredentialType::EOS_ECT_EPIC, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::SteamSessionTicket, { EOS_EExternalCredentialType::EOS_ECT_STEAM_SESSION_TICKET, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::PsnIdToken, { EOS_EExternalCredentialType::EOS_ECT_PSN_ID_TOKEN, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::XblXstsToken, { EOS_EExternalCredentialType::EOS_ECT_XBL_XSTS_TOKEN, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::DiscordAccessToken, { EOS_EExternalCredentialType::EOS_ECT_DISCORD_ACCESS_TOKEN, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::GogSessionTicket, { EOS_EExternalCredentialType::EOS_ECT_GOG_SESSION_TICKET, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::NintendoIdToken, { EOS_EExternalCredentialType::EOS_ECT_NINTENDO_ID_TOKEN, EEOSConnectTranslationFlags::DisplayName } },
		{ ExternalLoginType::NintendoNsaIdToken, { EOS_EExternalCredentialType::EOS_ECT_NINTENDO_NSA_ID_TOKEN, EEOSConnectTranslationFlags::DisplayName } },
		{ ExternalLoginType::UplayAccessToken, { EOS_EExternalCredentialType::EOS_ECT_UPLAY_ACCESS_TOKEN, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::OpenIdAccessToken, { EOS_EExternalCredentialType::EOS_ECT_OPENID_ACCESS_TOKEN, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::DeviceIdAccessToken, { EOS_EExternalCredentialType::EOS_ECT_DEVICEID_ACCESS_TOKEN, EEOSConnectTranslationFlags::DisplayName } },
		{ ExternalLoginType::AppleIdToken, { EOS_EExternalCredentialType::EOS_ECT_APPLE_ID_TOKEN, EEOSConnectTranslationFlags::DisplayName } },
		{ ExternalLoginType::GoogleIdToken, { EOS_EExternalCredentialType::EOS_ECT_GOOGLE_ID_TOKEN, EEOSConnectTranslationFlags::DisplayName } },
		{ ExternalLoginType::OculusUserIdNonce, { EOS_EExternalCredentialType::EOS_ECT_OCULUS_USERID_NONCE, EEOSConnectTranslationFlags::DisplayName } },
		{ ExternalLoginType::ItchioJwt, { EOS_EExternalCredentialType::EOS_ECT_ITCHIO_JWT, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::ItchioKey, { EOS_EExternalCredentialType::EOS_ECT_ITCHIO_KEY, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::EpicIdToken, { EOS_EExternalCredentialType::EOS_ECT_EPIC_ID_TOKEN, EEOSConnectTranslationFlags::None } },
		{ ExternalLoginType::AmazonAccessToken, { EOS_EExternalCredentialType::EOS_ECT_AMAZON_ACCESS_TOKEN, EEOSConnectTranslationFlags::DisplayName } },
	};

	return SupportedLoginTranslatorTraits.Find(ExternalLoginType);
}

FEpicGameConnectLoginOptions::FEpicGameConnectLoginOptions(FEpicGameConnectLoginOptions&& Other)
{
	*this = MoveTemp(Other);
}

FEpicGameConnectLoginOptions& FEpicGameConnectLoginOptions::operator=(FEpicGameConnectLoginOptions&& Other)
{
	ApiVersion = Other.ApiVersion;
	Credentials = nullptr;
	UserLoginInfo = nullptr;

	if (Other.Credentials)
	{
		ExternalAuthTokenUtf8 = MoveTemp(Other.ExternalAuthTokenUtf8);
		CredentialsData = Other.CredentialsData;
		CredentialsData.Token = ExternalAuthTokenUtf8.GetData();
		Credentials = &CredentialsData;
		Other.CredentialsData = {};
	}

	if (Other.UserLoginInfo)
	{
		memcpy(DisplayNameUtf8, Other.DisplayNameUtf8, sizeof(DisplayNameUtf8));
		UserLoginInfoData = Other.UserLoginInfoData;
		UserLoginInfoData.DisplayName = DisplayNameUtf8;
		UserLoginInfo = &UserLoginInfoData;
		Other.UserLoginInfo = nullptr;
		Other.UserLoginInfoData = {};
	}

	return *this;
}

FEpicGameConnectLoginOptions::FEpicGameConnectLoginOptions()
{
	// EOS_Connect_LoginOptions init
	ApiVersion = 2;
	UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_LOGIN_API_LATEST, 2);
	Credentials = &CredentialsData;
	UserLoginInfo = nullptr;

	// EOS_Connect_Credentials init
	CredentialsData.ApiVersion = 1;
	UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_CREDENTIALS_API_LATEST, 1);
	CredentialsData.Token = nullptr;

	// EOS_Connect_UserLoginInfo init
	UserLoginInfoData.ApiVersion = 2;
	UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_USERLOGININFO_API_LATEST, 2);
	UserLoginInfoData.DisplayName = DisplayNameUtf8;
	UserLoginInfoData.NsaIdToken = nullptr;
}

TDefaultErrorResultInternal<FEpicGameConnectLoginOptions> FEpicGameConnectLoginOptions::Create(FPlatformUserId PlatformUserId, const FExternalAuthToken& ExternalAuthToken)
{
	const FEOSConnectTranslationTraits* TranslatorTraits = GetConnectTranslationTraits(ExternalAuthToken.Type);
	if (TranslatorTraits == nullptr)
	{
		UE_LOGF(LogOnlineServices, Warning, "FEpicGameConnectLoginOptions::Create: Failed - Unsupported external auth type: %ls", *ExternalAuthToken.Type.ToString());
		return TDefaultErrorResultInternal<FEpicGameConnectLoginOptions>(Errors::InvalidParams());
	}

	FEpicGameConnectLoginOptions EOSConnectLoginOptions;
	if (EnumHasAnyFlags(TranslatorTraits->Flags, EEOSConnectTranslationFlags::DisplayName))
	{
		// Todo: Lookup platform OSS Auth interface to resolve display name using PlatformUserId.
		FCStringAnsi::Strncpy(EOSConnectLoginOptions.DisplayNameUtf8, "PlatformUser", sizeof(EOSConnectLoginOptions.DisplayNameUtf8));
		EOSConnectLoginOptions.UserLoginInfo = &EOSConnectLoginOptions.UserLoginInfoData;
	}

	EOSConnectLoginOptions.ExternalAuthTokenUtf8.SetNumZeroed(ExternalAuthToken.Data.Len() + 1);
	FCStringAnsi::Strncpy(EOSConnectLoginOptions.ExternalAuthTokenUtf8.GetData(), TCHAR_TO_UTF8(*ExternalAuthToken.Data), EOSConnectLoginOptions.ExternalAuthTokenUtf8.Num());
	EOSConnectLoginOptions.CredentialsData.Token = EOSConnectLoginOptions.ExternalAuthTokenUtf8.GetData();
	EOSConnectLoginOptions.CredentialsData.Type = TranslatorTraits->Type;
	return TDefaultErrorResultInternal<FEpicGameConnectLoginOptions>(MoveTemp(EOSConnectLoginOptions));
}

enum class EEOSAuthTranslationFlags : uint8
{
	None = 0,
	SetId = 1 << 0,
	SetTokenFromString = 1 << 1,
	SetTokenFromExternalAuth = 1 << 2,
};
ENUM_CLASS_FLAGS(EEOSAuthTranslationFlags);

struct FEOSAuthTranslationTraits
{
	EOS_ELoginCredentialType Type;
	EEOSAuthTranslationFlags Flags;
};

struct FEOSExternalAuthTranslationTraits
{
	EOS_EExternalCredentialType Type;
};

TSharedPtr<FAccountInfoEpicGame> FAccountInfoRegistryEpicGame::Find(FPlatformUserId PlatformUserId) const
{
	return StaticCastSharedPtr<FAccountInfoEpicGame>(Super::Find(PlatformUserId));
}

TSharedPtr<FAccountInfoEpicGame> FAccountInfoRegistryEpicGame::Find(FAccountId AccountId) const
{
	return StaticCastSharedPtr<FAccountInfoEpicGame>(Super::Find(AccountId));
}

TSharedPtr<FAccountInfoEpicGame> FAccountInfoRegistryEpicGame::Find(EOS_ProductUserId ProductUserId) const
{
	return Find(FindAccountId(EOnlineServices::EpicGame, ProductUserId));
}

void FAccountInfoRegistryEpicGame::Register(const TSharedRef<FAccountInfoEpicGame>& AccountInfo)
{
	FWriteScopeLock Lock(IndexLock);
	DoRegister(AccountInfo);
}

void FAccountInfoRegistryEpicGame::Unregister(FAccountId AccountId)
{
	if (TSharedPtr<FAccountInfoEpicGame> AccountInfo = Find(AccountId))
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

FAuthEpicGame::FAuthEpicGame(FOnlineServicesEpicGame& InServices)
	: Super(InServices)
{
}

void FAuthEpicGame::Initialize()
{
	Super::Initialize();

	ConnectHandle = EOS_Platform_GetConnectInterface(*GetServices<FOnlineServicesEpicCommon>().GetEOSPlatformHandle());
	check(ConnectHandle != nullptr);

	RegisterHandlers();
}

void FAuthEpicGame::PreShutdown()
{
	Super::PreShutdown();

	UnregisterHandlers();
}

TOnlineAsyncOpHandle<FAuthLogin> FAuthEpicGame::Login(FAuthLogin::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthLogin> Op = GetOp<FAuthLogin>(MoveTemp(Params));

	// Login in AuthEpicGame supports calling "Login" again with an updated external auth token to
	// avoid service interruption when the connect token expires.

	// Set up operation data.
	Op->Then([this](TOnlineAsyncOp<FAuthLogin>& InAsyncOp)
	{
		const FAuthLogin::Params& Params = InAsyncOp.GetParams();

		// Connect login requires external auth.
		if (Params.CredentialsType != LoginCredentialsType::ExternalAuth || !Params.CredentialsToken.IsType<FExternalAuthToken>())
		{
			InAsyncOp.SetError(Errors::InvalidParams());
			return;
		}

		TSharedPtr<FAccountInfoEpicGame> AccountInfo = AccountInfoRegistry.Find(Params.PlatformUserId);
		if (!AccountInfo)
		{
			AccountInfo = MakeShared<FAccountInfoEpicGame>();
			AccountInfo->PlatformUserId = Params.PlatformUserId;
			AccountInfo->LoginStatus = ELoginStatus::NotLoggedIn;
		}

		// Set user auth data on operation.
		InAsyncOp.Data.Set<TSharedRef<FAccountInfoEpicGame>>(AccountInfoKey, AccountInfo.ToSharedRef());
	})
	// Fetch external auth credentials for connect login.
	.Then([this](TOnlineAsyncOp<FAuthLogin>& InAsyncOp)
	{
		const FAuthLogin::Params& Params = InAsyncOp.GetParams();
		const TSharedRef<FAccountInfoEpicGame>& AccountInfo = GetOpDataChecked<TSharedRef<FAccountInfoEpicGame>>(InAsyncOp, AccountInfoKey);

		FAuthEpicGameLoginConfig AuthEpicGameLoginConfig;
		LoadConfig(AuthEpicGameLoginConfig, TEXT("Login"));

		FAuthLoginConnectEpicGameImpl::Params LoginParams;
		LoginParams.PlatformUserId = Params.PlatformUserId;
		LoginParams.ExternalAuthToken = Params.CredentialsToken.Get<FExternalAuthToken>();
		LoginParams.bAutoCreateAccount = AuthEpicGameLoginConfig.bAutoCreateAccount;

		TPromise<void> Promise;
		TFuture<void> Future = Promise.GetFuture();

		// Attempt connect login.
		LoginConnectImpl(MoveTemp(LoginParams))
		.Next([this, AccountInfo, Op = InAsyncOp.AsShared(), Promise = MoveTemp(Promise)](TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>&& LoginResult) mutable -> void
		{
			if (LoginResult.IsError())
			{
				UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicGame::Login] Failure: LoginConnectImpl %ls", *LoginResult.GetErrorValue().GetLogString());
				Op->SetError(Errors::Unknown(MoveTemp(LoginResult.GetErrorValue())));
			}
			else
			{
				// Successful login.
				AccountInfo->AccountId = CreateAccountId(LoginResult.GetOkValue().ProductUserId);
			}
			Promise.EmplaceValue();
		});

		return Future;
	})
	// bookkeeping and notifications.
	.Then([this](TOnlineAsyncOp<FAuthLogin>& InAsyncOp)
	{
		const TSharedRef<FAccountInfoEpicGame>& AccountInfo = GetOpDataChecked<TSharedRef<FAccountInfoEpicGame>>(InAsyncOp, AccountInfoKey);

		if (IsOnlineStatus(AccountInfo->LoginStatus))
		{
			UE_LOGF(LogOnlineServices, Log, "[FAuthEpicGame::Login] Successfully refreshed logged in as [%ls]", *ToLogString(AccountInfo->AccountId));
		}
		else
		{
			AccountInfo->LoginStatus = ELoginStatus::LoggedIn;
			AccountInfoRegistry.Register(AccountInfo);

			UE_LOGF(LogOnlineServices, Log, "[FAuthEpicGame::Login] Successfully logged in as [%ls]", *ToLogString(AccountInfo->AccountId));
			OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfo, AccountInfo->LoginStatus });
		}

		InAsyncOp.SetResult(FAuthLogin::Result{AccountInfo});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FAuthLogout> FAuthEpicGame::Logout(FAuthLogout::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthLogout> Op = GetOp<FAuthLogout>(MoveTemp(Params));

	// Set up operation data.
	Op->Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp)
	{
		const FAuthLogout::Params& Params = InAsyncOp.GetParams();
		TSharedPtr<FAccountInfoEpicGame> AccountInfo = AccountInfoRegistry.Find(Params.LocalAccountId);
		if (!AccountInfo)
		{
			InAsyncOp.SetError(Errors::InvalidUser());
			return;
		}

		// Set user auth data on operation.
		InAsyncOp.Data.Set<TSharedRef<FAccountInfoEpicGame>>(AccountInfoKey, AccountInfo.ToSharedRef());
	})
	// Step 2: Log out of EOS Connect. Best effort: a failure is logged and the logout continues.
	.Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp, TPromise<const EOS_Connect_LogoutCallbackInfo*>&& Promise)
	{
		const TSharedRef<FAccountInfoEpicGame>& AccountInfo = GetOpDataChecked<TSharedRef<FAccountInfoEpicGame>>(InAsyncOp, AccountInfoKey);
		const EOS_ProductUserId ProductUserId = GetProductUserId(AccountInfo->AccountId);
		if (EOS_ProductUserId_IsValid(ProductUserId) != EOS_TRUE
			|| EOS_Connect_GetLoginStatus(ConnectHandle, ProductUserId) != EOS_ELoginStatus::EOS_LS_LoggedIn)
		{
			Promise.EmplaceValue(nullptr);
			return;
		}

		EOS_Connect_LogoutOptions LogoutOptions = {};
		LogoutOptions.ApiVersion = 1;
		UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_LOGOUT_API_LATEST, 1);
		LogoutOptions.LocalUserId = ProductUserId;

		EOS_Async(EOS_Connect_Logout, ConnectHandle, LogoutOptions, MoveTemp(Promise));
	})
	// Step 3: Unregister the user.
	.Then([this](TOnlineAsyncOp<FAuthLogout>& InAsyncOp, const EOS_Connect_LogoutCallbackInfo* Data)
	{
		const TSharedRef<FAccountInfoEpicGame>& AccountInfo = GetOpDataChecked<TSharedRef<FAccountInfoEpicGame>>(InAsyncOp, AccountInfoKey);

		if (Data)
		{
			UE_CLOGF(Data->ResultCode != EOS_EResult::EOS_Success, LogOnlineServices, Warning, "[FAuthEpicGame::Logout] EOS_Connect_Logout failed [%ls] Result: [%s]",
				*ToLogString(AccountInfo->AccountId), LexToUtf8String(Data->ResultCode));
		}

		// The Connect logout fires OnConnectLoginStatusChanged, which may already have broadcast and unregistered the user.
		if (AccountInfoRegistry.Find(AccountInfo->AccountId))
		{
			AccountInfo->LoginStatus = ELoginStatus::NotLoggedIn;
			OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfo, AccountInfo->LoginStatus });
			AccountInfoRegistry.Unregister(AccountInfo->AccountId);
		}

		UE_LOGF(LogOnlineServices, Log, "[FAuthEpicGame::Logout] Successfully logged out [%ls] ConnectLogoutAttempted[%d]", *ToLogString(AccountInfo->AccountId), Data != nullptr);
		InAsyncOp.SetResult(FAuthLogout::Result{});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FAuthCreateAccount> FAuthEpicGame::CreateAccount(FAuthCreateAccount::Params&& Params)
{
	TOnlineAsyncOpRef<FAuthCreateAccount> Op = GetOp<FAuthCreateAccount>(MoveTemp(Params));
	// Step 1: Set up operation data.
	Op->Then([this](TOnlineAsyncOp<FAuthCreateAccount>& InAsyncOp)
	{
		const FAuthCreateAccount::Params& Params = InAsyncOp.GetParams();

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

		InAsyncOp.Data.Set<FLoginContinuationData>(ContinuanceTokenKey, *ContinuanceData);
	})
	// Step 2: Call CreateUser
	.Then([this](TOnlineAsyncOp<FAuthCreateAccount>& InAsyncOp, TPromise<const EOS_Connect_CreateUserCallbackInfo*>&& Promise)
	{
		const FAuthCreateAccount::Params& Params = InAsyncOp.GetParams();
		const FLoginContinuationData& LoginContinuationData = GetOpDataChecked<FLoginContinuationData>(InAsyncOp, ContinuanceTokenKey);

		EOS_Connect_CreateUserOptions CreateUserOptions = {};
		CreateUserOptions.ApiVersion = 1;
		CreateUserOptions.ContinuanceToken = LoginContinuationData.ContinuanceToken;
		UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_CREATEUSER_API_LATEST, 1);

		EOS_Async(EOS_Connect_CreateUser, ConnectHandle, CreateUserOptions, MoveTemp(Promise));
	})
	// Step 3: Handle CreateUser result
	.Then([this](TOnlineAsyncOp<FAuthCreateAccount>& InAsyncOp, const EOS_Connect_CreateUserCallbackInfo* Data)
	{
		if (Data->ResultCode != EOS_EResult::EOS_Success)
		{
			UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicGame::CreateAccount] EOS_Connect_CreateUser Result: [%s]", LexToUtf8String(Data->ResultCode));
			InAsyncOp.SetError(Errors::FromEOSResult(Data->ResultCode));
			return;
		}

		const FAuthCreateAccount::Params& Params = InAsyncOp.GetParams();

		// Remove continuance token.
		FUserScopedData* UserData = GetUserScopedData(Params.PlatformUserId);
		check(UserData);
		UserData->LastLoginContinuationId = FLoginContinuationId();
		UserData->LoginContinuations.SetNum(Algo::RemoveIf(UserData->LoginContinuations, [&Params](const FLoginContinuationData& Continuation)
			{
				return Continuation.ContinuationId == Params.ContinuationId;
			}));

		// Create FAccountInfo for user.
		TSharedRef<FAccountInfoEpicGame> AccountInfoEOS = MakeShared<FAccountInfoEpicGame>();
		AccountInfoEOS->PlatformUserId = Params.PlatformUserId;
		AccountInfoEOS->AccountId = FindAccountIdChecked(EOnlineServices::EpicGame, Data->LocalUserId);
		AccountInfoEOS->LoginStatus = ELoginStatus::LoggedIn;
		AccountInfoRegistry.Register(AccountInfoEOS);

		UE_LOGF(LogOnlineServices, Log, "[FAuthEpicGame::CreateAccount] Successfully logged in. AccountId: %ls", *ToLogString(AccountInfoEOS->AccountId));
		OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfoEOS, AccountInfoEOS->LoginStatus });

		InAsyncOp.SetResult(FAuthCreateAccount::Result{AccountInfoEOS});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

TOnlineResult<FAuthGetLinkAccountContinuationId> FAuthEpicGame::GetLinkAccountContinuationId(FAuthGetLinkAccountContinuationId::Params&& Params) const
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

TOnlineResult<FAuthGetRelyingParty> FAuthEpicGame::GetRelyingParty(FAuthGetRelyingParty::Params&& Params) const
{
	IEOSSDKManager* Manager = IEOSSDKManager::Get();
	const FString& PlatformConfigName = GetServices<FOnlineServicesEpicGame>().GetEOSPlatformHandle()->GetConfigName();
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

TFuture<TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>> FAuthEpicGame::LoginConnectImpl(FAuthLoginConnectEpicGameImpl::Params&& LoginParams)
{
	TDefaultErrorResultInternal<FEpicGameConnectLoginOptions> LoginOptionsResult = FEpicGameConnectLoginOptions::Create(LoginParams.PlatformUserId, LoginParams.ExternalAuthToken);
	if (LoginOptionsResult.IsError())
	{
		return MakeFulfilledPromise<TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>>(MoveTemp(LoginOptionsResult.GetErrorValue())).GetFuture();
	}

	TPromise<TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>> Promise;
	TFuture<TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>> Future = Promise.GetFuture();

	EOS_Async(EOS_Connect_Login, ConnectHandle, MoveTemp(LoginOptionsResult.GetOkValue()),
		[this, LoginParams = MoveTemp(LoginParams), Promise = MoveTemp(Promise)](const EOS_Connect_LoginCallbackInfo* Data) mutable -> void
	{
		UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicGame::LoginConnect] EOS_Connect_Login Result: [%s]", LexToUtf8String(Data->ResultCode));

		if (Data->ResultCode == EOS_EResult::EOS_Success)
		{
			Promise.SetValue(TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>(FAuthLoginConnectEpicGameImpl::Result{ Data->LocalUserId }));
		}
		else if (Data->ResultCode == EOS_EResult::EOS_InvalidUser && Data->ContinuanceToken != nullptr)
		{
			if (LoginParams.bAutoCreateAccount)
			{
				EOS_Connect_CreateUserOptions CreateUserOptions = {};
				CreateUserOptions.ApiVersion = 1;
				CreateUserOptions.ContinuanceToken = Data->ContinuanceToken;
				UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_CREATEUSER_API_LATEST, 1);

				EOS_Async(EOS_Connect_CreateUser, ConnectHandle, CreateUserOptions,
				[Promise = MoveTemp(Promise)](const EOS_Connect_CreateUserCallbackInfo* Data) mutable -> void
				{
					if (Data->ResultCode == EOS_EResult::EOS_Success)
					{
						Promise.SetValue(TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>(FAuthLoginConnectEpicGameImpl::Result{ Data->LocalUserId }));
					}
					else
					{
						UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicGame::LoginConnect] EOS_Connect_CreateUser Result: [%s]", LexToUtf8String(Data->ResultCode));
						Promise.SetValue(TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>(Errors::FromEOSResult(Data->ResultCode)));
					}
				});
			}
			else
			{
				UE_LOGF(LogOnlineServices, Verbose, "[FAuthEpicGame::LoginConnect] Saving continuance token.");
				if (FUserScopedData* UserData = GetOrCreateUserScopedData(LoginParams.PlatformUserId))
				{
					UserData->LastLoginContinuationId = FLoginContinuationId(EOnlineServices::EpicGame, NextLoginContinuationId++);
					UserData->LoginContinuations.Add(FLoginContinuationData{ UserData->LastLoginContinuationId, Data->ContinuanceToken });
				}
				else
				{
					UE_LOGF(LogOnlineServices, Warning, "[FAuthEpicGame::LoginConnect] Failed to access user scoped data.");
				}

				Promise.SetValue(TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>(Errors::FromEOSResult(Data->ResultCode)));
			}
		}
		else
		{
			Promise.SetValue(TDefaultErrorResult<FAuthLoginConnectEpicGameImpl>(Errors::FromEOSResult(Data->ResultCode)));
		}
	});

	return Future;
}

void FAuthEpicGame::RegisterHandlers()
{
	{
		// Register for EOS connect connection status updates.
		const int ApiVersion = 1;
		UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_ADDNOTIFYLOGINSTATUSCHANGED_API_LATEST, ApiVersion);
		OnConnectLoginStatusChangedEOSEventRegistration = EOS_RegisterComponentEventHandler(
			this,
			ConnectHandle,
			ApiVersion,
			&EOS_Connect_AddNotifyLoginStatusChanged,
			&EOS_Connect_RemoveNotifyLoginStatusChanged,
			&FAuthEpicGame::OnConnectLoginStatusChanged);
	}

	{
		// Notification of a pending external token expiration ~10 minutes.
		const int ApiVersion = 1;
		UE_EOS_CHECK_API_MISMATCH(EOS_CONNECT_ADDNOTIFYAUTHEXPIRATION_API_LATEST, ApiVersion);
		OnConnectAuthNotifyExpirationEOSEventRegistration = EOS_RegisterComponentEventHandler(
			this,
			ConnectHandle,
			ApiVersion,
			&EOS_Connect_AddNotifyAuthExpiration,
			&EOS_Connect_RemoveNotifyAuthExpiration,
			&FAuthEpicGame::OnConnectAuthNotifyExpiration);
	}
}

void FAuthEpicGame::UnregisterHandlers()
{
	OnConnectLoginStatusChangedEOSEventRegistration = nullptr;
	OnConnectAuthNotifyExpirationEOSEventRegistration = nullptr;
}

void FAuthEpicGame::OnConnectLoginStatusChanged(const EOS_Connect_LoginStatusChangedCallbackInfo* Data)
{
	if (TSharedPtr<FAccountInfoEpicGame> AccountInfo = AccountInfoRegistry.Find(Data->LocalUserId))
	{
		// Check if the user was kicked offline.
		if (Data->CurrentStatus == EOS_ELoginStatus::EOS_LS_NotLoggedIn)
		{
			AccountInfo->LoginStatus = ELoginStatus::NotLoggedIn;
			OnAuthLoginStatusChangedEvent.Broadcast(FAuthLoginStatusChanged{ AccountInfo.ToSharedRef(), AccountInfo->LoginStatus});
			AccountInfoRegistry.Unregister(AccountInfo->AccountId);
		}
	}
}

void FAuthEpicGame::OnConnectAuthNotifyExpiration(const EOS_Connect_AuthExpirationCallbackInfo* Data)
{
	if (TSharedPtr<FAccountInfoEpicGame> AccountInfo = AccountInfoRegistry.Find(Data->LocalUserId))
	{
		OnAuthPendingAuthExpirationEvent.Broadcast(FAuthPendingAuthExpiration{ AccountInfo.ToSharedRef() });
	}
}

#if !UE_BUILD_SHIPPING
void FAuthEpicGame::CheckMetadata()
{
	// Metadata sanity check.
	ToLogString(FAuthLoginConnectEpicGameImpl::Params());
	ToLogString(FAuthLoginConnectEpicGameImpl::Result());
	ToLogString(FAuthHandleConnectAuthNotifyExpirationImpl::Params());
	ToLogString(FAuthHandleConnectAuthNotifyExpirationImpl::Result());
	ToLogString(FAccountInfoEpicGame());
	Meta::VisitFields(FAuthLoginConnectEpicGameImpl::Params(), [](const TCHAR* Name, auto& Field) { return false; });
	Meta::VisitFields(FAuthLoginConnectEpicGameImpl::Result(), [](const TCHAR* Name, auto& Field) { return false; });
	Meta::VisitFields(FAuthHandleConnectAuthNotifyExpirationImpl::Params(), [](const TCHAR* Name, auto& Field) { return false; });
	Meta::VisitFields(FAuthHandleConnectAuthNotifyExpirationImpl::Result(), [](const TCHAR* Name, auto& Field) { return false; });
}
#endif

const FAccountInfoRegistry& FAuthEpicGame::GetAccountInfoRegistry() const
{
	return AccountInfoRegistry;
}

FAuthEpicGame::FUserScopedData* FAuthEpicGame::GetUserScopedData(FPlatformUserId PlatformUserId)
{
	const int32 UserIndex = FPlatformMisc::GetUserIndexForPlatformUser(PlatformUserId);
	return UserScopedData.IsValidIndex(UserIndex) ? &UserScopedData[UserIndex] : nullptr;
}

const FAuthEpicGame::FUserScopedData* FAuthEpicGame::GetUserScopedData(FPlatformUserId PlatformUserId) const
{
	const int32 UserIndex = FPlatformMisc::GetUserIndexForPlatformUser(PlatformUserId);
	return UserScopedData.IsValidIndex(UserIndex) ? &UserScopedData[UserIndex] : nullptr;
}

FAuthEpicGame::FUserScopedData* FAuthEpicGame::GetOrCreateUserScopedData(FPlatformUserId PlatformUserId)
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

FAccountId FAuthEpicGame::CreateAccountId(const EOS_ProductUserId ProductUserId)
{
	return FOnlineAccountIdRegistryEpicGame::GetRegistered().FindOrAddAccountId(ProductUserId);
}

/* UE::Online */ }
