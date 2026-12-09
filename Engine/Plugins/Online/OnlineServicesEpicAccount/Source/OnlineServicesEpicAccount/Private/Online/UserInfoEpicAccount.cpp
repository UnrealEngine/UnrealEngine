// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/UserInfoEpicAccount.h"

#include "EOSShared.h"
#include "EOSSharedTypes.h"
#include "IEOSSDKManager.h"
#include "Online/OnlineErrorEpicCommon.h"
#include "Online/OnlineIdEpicAccount.h"
#include "Online/OnlineServicesEpicCommon.h"

#include "eos_sdk.h"
#include "eos_userinfo.h"

namespace UE::Online {

FUserInfoEpicAccount::FUserInfoEpicAccount(FOnlineServicesEpicCommon& InServices)
	: FUserInfoCommon(InServices)
{
}

void FUserInfoEpicAccount::Initialize()
{
	Super::Initialize();

	UserInfoHandle = EOS_Platform_GetUserInfoInterface(*GetServices<FOnlineServicesEpicCommon>().GetEOSPlatformHandle());
	check(UserInfoHandle != nullptr);
}

TOnlineAsyncOpHandle<FQueryUserInfo> FUserInfoEpicAccount::QueryUserInfo(FQueryUserInfo::Params&& InParams)
{
	TOnlineAsyncOpRef<FQueryUserInfo> Op = GetJoinableOp<FQueryUserInfo>(MoveTemp(InParams));
	if (!Op->IsReady())
	{
		const FQueryUserInfo::Params& Params = Op->GetParams();

		if (!Services.Get<IAuth>()->IsLoggedIn(Params.LocalAccountId))
		{
			Op->SetError(Errors::NotLoggedIn());
			return Op->GetHandle();
		}

		if (Params.AccountIds.IsEmpty())
		{
			Op->SetError(Errors::InvalidParams());
			return Op->GetHandle();
		}

		for (const FAccountId TargetAccountId : Params.AccountIds)
		{
			const EOS_EpicAccountId TargetUserEasId = GetEpicAccountId(TargetAccountId);
			if (!EOS_EpicAccountId_IsValid(TargetUserEasId))
			{
				Op->SetError(Errors::InvalidParams());
				return Op->GetHandle();
			}
		}

		Op->Then([this](TOnlineAsyncOp<FQueryUserInfo>& Op)
		{
			const FQueryUserInfo::Params& Params = Op.GetParams();

			struct FParallelQueryState {
				TArray<FAccountId> WaitingFor;
				EOS_EResult Result = EOS_EResult::EOS_Success;
			};

			Op.Data.Set(TEXT("ParallelQueryState"), FParallelQueryState{
				.WaitingFor = Params.AccountIds
			});
			
			for (const FAccountId TargetAccountId : Params.AccountIds)
			{
				EOS_UserInfo_QueryUserInfoOptions QueryUserInfoOptions = {};
				QueryUserInfoOptions.ApiVersion = 1;
				UE_EOS_CHECK_API_MISMATCH(EOS_USERINFO_QUERYUSERINFO_API_LATEST, 1);
				QueryUserInfoOptions.LocalUserId = GetEpicAccountIdChecked(Params.LocalAccountId);
				QueryUserInfoOptions.TargetUserId = GetEpicAccountIdChecked(TargetAccountId);

				EOS_Async(EOS_UserInfo_QueryUserInfo, UserInfoHandle, QueryUserInfoOptions, [WeakOp = Op.AsWeak()](const EOS_UserInfo_QueryUserInfoCallbackInfo* CallbackInfo)
				{
					TSharedPtr<TOnlineAsyncOp<FQueryUserInfo>> Op = WeakOp.Pin();
					if (!Op)
					{
						return;
					}

					FParallelQueryState* State = Op->Data.Get<FParallelQueryState>(TEXT("ParallelQueryState"));
					check(State);

					if (CallbackInfo->ResultCode != EOS_EResult::EOS_Success
						// EOS_NotFound is returned when the account is disabled. Treat this as a success case to not fail the whole op.
						&& CallbackInfo->ResultCode != EOS_EResult::EOS_NotFound)
					{
						UE_LOGF(LogOnlineServices, Warning, "EOS_UserInfo_QueryUserInfo LocalUser=[%ls] TargetUser=[%ls] Result=[%ls]",
							*LexToString(CallbackInfo->LocalUserId),
							*LexToString(CallbackInfo->TargetUserId),
							*LexToString(CallbackInfo->ResultCode));
						State->Result = CallbackInfo->ResultCode;
					}

					State->WaitingFor.Remove(CreateAccountId(CallbackInfo->TargetUserId));
					if (State->WaitingFor.IsEmpty())
					{
						if (State->Result == EOS_EResult::EOS_Success)
						{
							Op->SetResult({});
						}
						else
						{
							Op->SetError(Errors::FromEOSResult(State->Result));
						}
					}
				});
			}
		});

		Op->Enqueue(GetSerialQueue());
	}
	return Op->GetHandle();
}

TOnlineResult<FGetUserInfo> FUserInfoEpicAccount::GetUserInfo(FGetUserInfo::Params&& Params)
{
	if (!Services.Get<IAuth>()->IsLoggedIn(Params.LocalAccountId))
	{
		return TOnlineResult<FGetUserInfo>(Errors::NotLoggedIn());
	}

	const EOS_EpicAccountId TargetUserEasId = GetEpicAccountId(Params.AccountId);
	if (!EOS_EpicAccountId_IsValid(TargetUserEasId))
	{
		return TOnlineResult<FGetUserInfo>(Errors::InvalidParams());
	}

	EOS_UserInfo_BestDisplayName* EosBestDisplayName = nullptr;
	ON_SCOPE_EXIT
	{
		if (EosBestDisplayName)
		{
			EOS_UserInfo_BestDisplayName_Release(EosBestDisplayName);
		}
	};

	EOS_UserInfo* EosUserInfo = nullptr;
	ON_SCOPE_EXIT
	{
		if (EosUserInfo)
		{
			EOS_UserInfo_Release(EosUserInfo);
		}
	};

	auto CopyBestDisplayNameWithPlatform = [this, &Params, TargetUserEasId](EOS_UserInfo_BestDisplayName** EosBestDisplayName, const EOS_OnlinePlatformType& OnlinePlatformType)
	{
		EOS_UserInfo_CopyBestDisplayNameWithPlatformOptions WithPlatformOptions = {};
		WithPlatformOptions.ApiVersion = 1;
		UE_EOS_CHECK_API_MISMATCH(EOS_USERINFO_COPYBESTDISPLAYNAMEWITHPLATFORM_API_LATEST, 1);
		WithPlatformOptions.LocalUserId = GetEpicAccountIdChecked(Params.LocalAccountId);
		WithPlatformOptions.TargetUserId = TargetUserEasId;

		if (OnlinePlatformType != EOS_OPT_Unknown)
		{
			WithPlatformOptions.TargetPlatformType = OnlinePlatformType;
		}
		else
		{
			UE_LOGF(LogOnlineServices, Verbose, "Online Platform Type unknown. User [%ls] will use Epic as default platform.", *ToLogString(Params.AccountId));

			WithPlatformOptions.TargetPlatformType = EOS_OPT_Epic;
		}		

		return EOS_UserInfo_CopyBestDisplayNameWithPlatform(UserInfoHandle, &WithPlatformOptions, EosBestDisplayName);
	};

	EOS_EResult EosResult;
	if (Params.DisplayNamePlatform.IsSet())
	{
		EOS_OnlinePlatformType NewOnlinePlatformType = EOnlinePlatformType_To_EOS_OnlinePlatformType(Params.DisplayNamePlatform.GetValue());
		EosResult = CopyBestDisplayNameWithPlatform(&EosBestDisplayName, NewOnlinePlatformType);
	}
	else
	{
		EOS_UserInfo_CopyBestDisplayNameOptions Options = {};
		Options.ApiVersion = 1;
		UE_EOS_CHECK_API_MISMATCH(EOS_USERINFO_COPYBESTDISPLAYNAME_API_LATEST, 1);
		Options.LocalUserId = GetEpicAccountIdChecked(Params.LocalAccountId);
		Options.TargetUserId = TargetUserEasId;

		EosResult = EOS_UserInfo_CopyBestDisplayName(UserInfoHandle, &Options, &EosBestDisplayName);

		// If CopyBestDisplayName doesn't return a valid value, we'll try to get the name for any platform, starting with the default (Epic)
		if (EosResult == EOS_EResult::EOS_UserInfo_BestDisplayNameIndeterminate || EosResult == EOS_EResult::EOS_NotFound)
		{
			static TArray<EOS_OnlinePlatformType> OnlinePlatformTypes = { EOS_OPT_Epic, EOS_OPT_PSN, EOS_OPT_XBL };

			// We'll only iterate through supported services providers
			for (const EOS_OnlinePlatformType& OnlinePlatformType : OnlinePlatformTypes)
			{
				EosResult = CopyBestDisplayNameWithPlatform(&EosBestDisplayName, OnlinePlatformType);

				if (EosResult == EOS_EResult::EOS_Success)
				{
					break;
				}
			}
		}

		// If even that didn't work, we default to the display name info in the UserInfo struct
		if (EosResult != EOS_EResult::EOS_Success)
		{
			EOS_UserInfo_CopyUserInfoOptions CopyUserInfoOptions = {};
			CopyUserInfoOptions.ApiVersion = 3;
			UE_EOS_CHECK_API_MISMATCH(EOS_USERINFO_COPYUSERINFO_API_LATEST, 3);
			CopyUserInfoOptions.LocalUserId = GetEpicAccountIdChecked(Params.LocalAccountId);
			CopyUserInfoOptions.TargetUserId = TargetUserEasId;

			EosResult = EOS_UserInfo_CopyUserInfo(UserInfoHandle, &CopyUserInfoOptions, &EosUserInfo);
			if (EosResult != EOS_EResult::EOS_Success)
			{
				UE_LOGF(LogOnlineServices, Warning, "EOS_UserInfo_CopyUserInfo LocalUser=[%ls] TargetUser=[%ls] Result=[%ls]",
					*LexToString(CopyUserInfoOptions.LocalUserId),
					*LexToString(CopyUserInfoOptions.TargetUserId),
					*LexToString(EosResult));
				return TOnlineResult<FGetUserInfo>(Errors::FromEOSResult(EosResult));
			}
		}
	}

	if (EosResult != EOS_EResult::EOS_Success)
	{
		UE_LOGF(LogOnlineServices, Warning, "GetUserInfo EOS call failed with result=[%ls]", *LexToString(EosResult));
		return TOnlineResult<FGetUserInfo>(Errors::FromEOSResult(EosResult));
	}

	FString DisplayName;

	if (EosBestDisplayName)
	{
		DisplayName = GetBestDisplayNameStr(*EosBestDisplayName);
	}
	else if (EosUserInfo)
	{
		DisplayName = GetUserInfoDisplayNameStr(*EosUserInfo);
	}

	TSharedRef<FUserInfo> UserInfo = MakeShared<FUserInfo>();
	UserInfo->AccountId = Params.AccountId;
	UserInfo->DisplayName = DisplayName;

	return TOnlineResult<FGetUserInfo>({ UserInfo });
}

/* UE::Online */ }
