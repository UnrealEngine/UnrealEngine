// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/LeaderboardsCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_leaderboards_types.h"

namespace UE::Online {

class FOnlineServicesEpicCommon;

class FLeaderboardsEpicGame : public FLeaderboardsCommon
{
public:
	using Super = FLeaderboardsCommon;

	ONLINESERVICESEPICGAME_API FLeaderboardsEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);

	// TOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;

	// ILeaderboards
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FReadEntriesForUsers> ReadEntriesForUsers(FReadEntriesForUsers::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FReadEntriesAroundRank> ReadEntriesAroundRank(FReadEntriesAroundRank::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FReadEntriesAroundUser> ReadEntriesAroundUser(FReadEntriesAroundUser::Params&& Params) override;

private:
	void ReadEntriesInRange(uint32 StartIndex, uint32 EndIndex, TArray<FLeaderboardEntry>& OutEntries, TArray<EOS_ProductUserId>& OutProductUserIds);

	EOS_HLeaderboards LeaderboardsHandle = nullptr;
};

/* UE::Online */ }
