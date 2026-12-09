// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include <jni.h>
THIRD_PARTY_INCLUDES_END

#include "OnlineAchievementGooglePlayCommon.h"
#include "OnlineLeaderboardGooglePlayCommon.h"

class FOnlineAsyncTaskGooglePlayLogin;
class FOnlineAsyncTaskGooglePlayFlushLeaderboards;
class FOnlineAsyncTaskGooglePlayQueryAchievements;
class FOnlineAsyncTaskGooglePlayQueryEvents;
class FOnlineAsyncTaskGooglePlayReadLeaderboard;
class FOnlineAsyncTaskGooglePlayWriteAchievements;

class FGooglePlayGamesWrapper
{
public:
	FGooglePlayGamesWrapper() = default;
	FGooglePlayGamesWrapper(const FGooglePlayGamesWrapper& Other) = delete;
	FGooglePlayGamesWrapper& operator=(const FGooglePlayGamesWrapper& Other) = delete;
	~FGooglePlayGamesWrapper();

	void Init();
	void Reset();

	bool Login(FOnlineAsyncTaskGooglePlayLogin* Task, const FString& InAuthCodeClientId, bool InForceRefreshToken);
	bool RequestLeaderboardScore(FOnlineAsyncTaskGooglePlayReadLeaderboard* Task, const FString& LeaderboardId);
	bool FlushLeaderboardsScores(FOnlineAsyncTaskGooglePlayFlushLeaderboards* Task, const TArray<FGooglePlayLeaderboardScore>& Scores);
	bool QueryAchievements(FOnlineAsyncTaskGooglePlayQueryAchievements* Task);
	bool WriteAchievements(FOnlineAsyncTaskGooglePlayWriteAchievements* Task, const TArray<FGooglePlayAchievementWriteData>& WriteAchievementsData);
	bool ShowAchievementsUI();
	bool ShowLeaderboardUI(const FString& LeaderboardName);
	// Play Games events are fire-and-forget counters, so no async task/callback is needed.
	bool IncrementEvent(const FString& EventId, int32 IncrementAmount);
	// Reads back the local player's event counters via EventsClient.load; results marshaled through the async task.
	bool QueryEvents(FOnlineAsyncTaskGooglePlayQueryEvents* Task);
	// Game Stats: buffer an event with typed properties (fire-and-forget). Types are the tags in OnlineGameStatsInterfaceGooglePlay.
	bool RecordGameStatsEvent(const FString& EventName, const TArray<FString>& Keys, const TArray<int32>& Types, const TArray<FString>& Values);
	// Game Stats: flush buffered events to Play Games (fire-and-forget).
	bool RequestGameStatsUpload();

private:
	jclass PlayGamesWrapperClass = nullptr;
	jmethodID LoginMethodId = nullptr;
	jmethodID RequestLeaderboardScoreId = nullptr;
	jmethodID SubmitLeaderboardsScoresId = nullptr;
	jmethodID QueryAchievementsId = nullptr;
	jmethodID WriteAchievementsId = nullptr;
	jmethodID ShowAchievementsUIId = nullptr;
	jmethodID ShowLeaderboardUIId = nullptr;
	jmethodID IncrementEventId = nullptr;
	jmethodID QueryEventsId = nullptr;
	jmethodID RecordGameStatsEventId = nullptr;
	jmethodID RequestGameStatsUploadId = nullptr;
};
