// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/AchievementsCommon.h"
#include "Online/OnlineServicesEpicGameTypes.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_achievements_types.h"

namespace UE::Online {

class FOnlineServicesEpicCommon;

class FAchievementsEpicGame : public FAchievementsCommon
{
public:
	using Super = FAchievementsCommon;

	ONLINESERVICESEPICGAME_API FAchievementsEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);
	virtual ~FAchievementsEpicGame() = default;

	// IOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;
	ONLINESERVICESEPICGAME_API virtual void Shutdown() override;

	// IAchievements
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FQueryAchievementDefinitions> QueryAchievementDefinitions(FQueryAchievementDefinitions::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FGetAchievementIds> GetAchievementIds(FGetAchievementIds::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FGetAchievementDefinition> GetAchievementDefinition(FGetAchievementDefinition::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FQueryAchievementStates> QueryAchievementStates(FQueryAchievementStates::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FGetAchievementState> GetAchievementState(FGetAchievementState::Params&& Params) const override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FUnlockAchievements> UnlockAchievements(FUnlockAchievements::Params&& Params) override;

protected:
	ONLINESERVICESEPICGAME_API void HandleAchievementsUnlocked(const EOS_Achievements_OnAchievementsUnlockedCallbackV2Info* Data);

	ONLINESERVICESEPICGAME_API FAccountId FindAccountId(const EOS_ProductUserId ProductUserId);

	EOS_HAchievements AchievementsHandle = nullptr;

	using FAchievementDefinitionMap = TMap<FString, FAchievementDefinition>;
	TOptional<FAchievementDefinitionMap> AchievementDefinitions;

	FEOSEventRegistrationPtr OnAchievementsUnlocked;
};

/* UE::Online */ }
