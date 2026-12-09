// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/ExternalUIEpicAccount.h"

#include "EOSShared.h"
#include "IEOSSDKManager.h"
#include "Online/OnlineIdEpicAccount.h"
#include "Online/OnlineServicesEpicCommon.h"
#include "Online/OnlineErrorEpicCommon.h"

#include "eos_sdk.h"
#include "eos_ui.h"

namespace UE::Online {

FExternalUIEpicAccount::FExternalUIEpicAccount(FOnlineServicesEpicCommon& InServices)
	: Super(InServices)
{
}

FExternalUIEpicAccount::~FExternalUIEpicAccount() = default;

void FExternalUIEpicAccount::Initialize()
{
	Super::Initialize();

	UIHandle = EOS_Platform_GetUIInterface(*GetServices<FOnlineServicesEpicCommon>().GetEOSPlatformHandle());
	check(UIHandle != nullptr);

	RegisterEventHandlers();
}

void FExternalUIEpicAccount::PreShutdown()
{
	Super::PreShutdown();

	UnregisterEventHandlers();

	UIHandle = nullptr;
}

void FExternalUIEpicAccount::UpdateConfig()
{
	Super::UpdateConfig();
	LoadConfig(Config);
}

TOnlineAsyncOpHandle<FExternalUIShowLoginUI> FExternalUIEpicAccount::ShowLoginUI(FExternalUIShowLoginUI::Params&& Params)
{
	TOnlineAsyncOpRef<FExternalUIShowLoginUI> Op = GetOp<FExternalUIShowLoginUI>(MoveTemp(Params));
	if (Config.bShowLoginUIEnabled)
	{
		// Use account portal auth login
		Op->Then([this](TOnlineAsyncOp<FExternalUIShowLoginUI>& InAsyncOp)
		{
			FAuthLogin::Params AuthLoginParams;
			AuthLoginParams.PlatformUserId = InAsyncOp.GetParams().PlatformUserId;
			AuthLoginParams.CredentialsType = TEXT("accountportal");
			AuthLoginParams.Scopes = InAsyncOp.GetParams().Scopes;

			TPromise<void>* Promise = new TPromise<void>();
			TFuture<void> Future = Promise->GetFuture();
			GetServices().GetAuthInterface()->Login(MoveTemp(AuthLoginParams))
				.OnComplete([Op = InAsyncOp.AsShared(), Promise](const TOnlineResult<FAuthLogin>& AuthLoginResult) mutable
				{
					if (AuthLoginResult.IsOk())
					{
						FExternalUIShowLoginUI::Result ExtUIShowLoginResult = { AuthLoginResult.GetOkValue().AccountInfo };
						Op->SetResult(CopyTemp(ExtUIShowLoginResult));
					}
					else
					{
						Op->SetError(CopyTemp(AuthLoginResult.GetErrorValue()));
					}
					Promise->SetValue();
					delete Promise;
				});
			return Future;
		}).Enqueue(GetSerialQueue());
	}
	else
	{
		Op->SetError(Errors::NotImplemented());
	}
	return Op->GetHandle();
}

TOnlineAsyncOpHandle<FExternalUIShowFriendsUI> FExternalUIEpicAccount::ShowFriendsUI(FExternalUIShowFriendsUI::Params&& Params)
{
	TOnlineAsyncOpRef<FExternalUIShowFriendsUI> Op = GetOp<FExternalUIShowFriendsUI>(MoveTemp(Params));

	EOS_EpicAccountId LocalUserEasId = GetEpicAccountId(Params.LocalAccountId);
	if (!EOS_EpicAccountId_IsValid(LocalUserEasId))
	{
		UE_LOGF(LogOnlineServices, Warning, "[FExternalUIEpicAccount::ShowFriendsUI] LocalAccountId=[%ls] EpicAccountId not found", *ToLogString(Params.LocalAccountId));
		Op->SetError(Errors::Unknown()); // TODO
		return Op->GetHandle();
	}

	EOS_UI_ShowFriendsOptions ShowFriendsOptions = {};
	ShowFriendsOptions.ApiVersion = 1;
	UE_EOS_CHECK_API_MISMATCH(EOS_UI_SHOWFRIENDS_API_LATEST, 1);
	ShowFriendsOptions.LocalUserId = LocalUserEasId;

	Op->Then([this, ShowFriendsOptions](TOnlineAsyncOp<FExternalUIShowFriendsUI>& InAsyncOp, TPromise<const EOS_UI_ShowFriendsCallbackInfo*>&& Promise) mutable
	{
		EOS_Async(EOS_UI_ShowFriends, UIHandle, ShowFriendsOptions, MoveTemp(Promise));
	})
	.Then([this](TOnlineAsyncOp<FExternalUIShowFriendsUI>& InAsyncOp, const EOS_UI_ShowFriendsCallbackInfo* Data)
	{
		UE_LOGF(LogOnlineServices, Verbose, "[FExternalUIEpicAccount::ShowFriendsUI] EOS_UI_ShowFriends Result [%ls] for User [%ls].", *LexToString(Data->ResultCode), *LexToString(Data->LocalUserId));

		if (Data->ResultCode == EOS_EResult::EOS_Success)
		{
			FExternalUIShowFriendsUI::Result Result = {};
			InAsyncOp.SetResult(MoveTemp(Result));
		}
		else
		{
			InAsyncOp.SetError(Errors::FromEOSResult(Data->ResultCode));
		}
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

void FExternalUIEpicAccount::RegisterEventHandlers()
{
	// This delegate would cause a crash when running a dedicated server
	if (!IsRunningDedicatedServer())
	{
		OnDisplaySettingsUpdated = EOS_RegisterComponentEventHandler(
			this,
			UIHandle,
			1,
			&EOS_UI_AddNotifyDisplaySettingsUpdated,
			&EOS_UI_RemoveNotifyDisplaySettingsUpdated,
			&FExternalUIEpicAccount::HandleDisplaySettingsUpdated);
		UE_EOS_CHECK_API_MISMATCH(EOS_UI_ADDNOTIFYDISPLAYSETTINGSUPDATED_API_LATEST, 1);
	}
}

void FExternalUIEpicAccount::UnregisterEventHandlers()
{
	OnDisplaySettingsUpdated = nullptr;
}

void FExternalUIEpicAccount::HandleDisplaySettingsUpdated(const EOS_UI_OnDisplaySettingsUpdatedCallbackInfo* Data)
{
	check(Data);
	FExternalUIProcessDisplaySettingsUpdatedImpl::Params Params;
	Params.bIsVisible = Data->bIsVisible == EOS_TRUE;
	Params.bIsExclusiveInput = Data->bIsExclusiveInput == EOS_TRUE;
	ProcessDisplaySettingsUpdatedImplOp(MoveTemp(Params));
}

TOnlineAsyncOpHandle<FExternalUIProcessDisplaySettingsUpdatedImpl> FExternalUIEpicAccount::ProcessDisplaySettingsUpdatedImplOp(FExternalUIProcessDisplaySettingsUpdatedImpl::Params&& Params)
{
	TOnlineAsyncOpRef<FExternalUIProcessDisplaySettingsUpdatedImpl> Op = GetOp<FExternalUIProcessDisplaySettingsUpdatedImpl>(MoveTemp(Params));

	Op->Then([this](TOnlineAsyncOp<FExternalUIProcessDisplaySettingsUpdatedImpl>& InAsyncOp)
	{
		const FExternalUIProcessDisplaySettingsUpdatedImpl::Params& Params = InAsyncOp.GetParams();

		UE_LOGF(LogOnlineServices, Log, "[FExternalUIEpicAccount::ProcessDisplaySettingsUpdatedImplOp] Display settings changed notification received. bIsVisible: %ls, bIsExclusiveInput: %ls", *::LexToString(Params.bIsVisible), *::LexToString(Params.bIsExclusiveInput));

		if (Params.bIsExclusiveInput != bLastReportedExclusiveInput)
		{
			bLastReportedExclusiveInput = Params.bIsExclusiveInput;
			OnExternalUIStatusChangedEvent.Broadcast(FExternalUIStatusChanged{ Params.bIsExclusiveInput });
		}

		InAsyncOp.SetResult(FExternalUIProcessDisplaySettingsUpdatedImpl::Result{});
	})
	.Enqueue(GetSerialQueue());

	return Op->GetHandle();
}

/* UE::Online */ }
