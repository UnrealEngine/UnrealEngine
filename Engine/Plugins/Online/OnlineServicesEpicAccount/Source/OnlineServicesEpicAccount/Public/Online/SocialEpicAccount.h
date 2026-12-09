// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EOSSharedTypes.h"
#include "Online/SocialCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_friends_types.h"
#include "eos_ui_types.h"

namespace UE::Online {

class FOnlineServicesEpicCommon;
	
class FSocialEpicAccount : public FSocialCommon
{
public:
	using Super = FSocialCommon;

	ONLINESERVICESEPICACCOUNT_API FSocialEpicAccount(FOnlineServicesEpicCommon& InServices);

	ONLINESERVICESEPICACCOUNT_API virtual void Initialize() override;
	ONLINESERVICESEPICACCOUNT_API virtual void PreShutdown() override;

	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FQueryFriends> QueryFriends(FQueryFriends::Params&& Params) override;
	ONLINESERVICESEPICACCOUNT_API virtual TOnlineResult<FGetFriends> GetFriends(FGetFriends::Params&& Params) override;
	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FSendFriendInvite> SendFriendInvite(FSendFriendInvite::Params&& Params) override;
	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FAcceptFriendInvite> AcceptFriendInvite(FAcceptFriendInvite::Params&& Params) override;
	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FRejectFriendInvite> RejectFriendInvite(FRejectFriendInvite::Params&& Params) override;
	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FBlockUser> BlockUser(FBlockUser::Params&& Params) override;

protected:
	ONLINESERVICESEPICACCOUNT_API void HandleFriendsUpdate(const EOS_Friends_OnFriendsUpdateInfo* Data);

	ONLINESERVICESEPICACCOUNT_API FAccountId FindAccountId(const EOS_EpicAccountId EpicAccountId);

	TMap<FAccountId, TMap<FAccountId, TSharedRef<FFriend>>> FriendsLists;
	EOS_HFriends FriendsHandle = nullptr;
	EOS_HUI UIHandle = nullptr;

	FEOSEventRegistrationPtr OnFriendsUpdate;
};

/* UE::Online */ }
