// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/UserInfoCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_userinfo_types.h"

#define UE_API ONLINESERVICESEPICACCOUNT_API

namespace UE::Online {

class FOnlineServicesEpicCommon;
	
class FUserInfoEpicAccount : public FUserInfoCommon
{
public:
	using Super = FUserInfoCommon;

	UE_API FUserInfoEpicAccount(FOnlineServicesEpicCommon& InServices);
	virtual ~FUserInfoEpicAccount() = default;

	// IOnlineComponent
	UE_API virtual void Initialize() override;

	// IUserInfo
	UE_API virtual TOnlineAsyncOpHandle<FQueryUserInfo> QueryUserInfo(FQueryUserInfo::Params&& Params) override;
	UE_API virtual TOnlineResult<FGetUserInfo> GetUserInfo(FGetUserInfo::Params&& Params) override;

protected:
	EOS_HUserInfo UserInfoHandle = nullptr;
};

/* UE::Online */ }

#undef UE_API