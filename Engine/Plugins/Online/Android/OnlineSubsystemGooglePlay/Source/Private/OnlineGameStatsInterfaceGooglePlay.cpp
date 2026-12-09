// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineGameStatsInterfaceGooglePlay.h"
#include "OnlineSubsystemGooglePlay.h"
#include "OnlineSubsystemNames.h"

namespace
{
	// Property value type tags shared with the Java side (GooglePlayGamesWrapper.RecordGameStatsEvent) so it can
	// call the matching PlayerGameEvent.Builder.addProperty overload. Keep in sync with the Java constants.
	enum EGameStatsPropType : int32
	{
		GameStatsProp_String = 0,
		GameStatsProp_Long = 1,
		GameStatsProp_Double = 2,
		GameStatsProp_Bool = 3,
	};
}

FOnlineGameStatsGooglePlay::FOnlineGameStatsGooglePlay(FOnlineSubsystemGooglePlay* InSubsystem)
	: Subsystem(InSubsystem)
{
}

void FOnlineGameStatsGooglePlay::RecordEvent(const FString& EventName, const FOnlineKeyValuePairs<FString, FVariantData>& Properties)
{
	TArray<FString> Keys;
	TArray<int32> Types;
	TArray<FString> Values;
	Keys.Reserve(Properties.Num());
	Types.Reserve(Properties.Num());
	Values.Reserve(Properties.Num());

	for (const TPair<FString, FVariantData>& Pair : Properties)
	{
		int32 TypeTag;
		switch (Pair.Value.GetType())
		{
			case EOnlineKeyValuePairDataType::Int32:
			case EOnlineKeyValuePairDataType::UInt32:
			case EOnlineKeyValuePairDataType::Int64:
			case EOnlineKeyValuePairDataType::UInt64:
				TypeTag = GameStatsProp_Long;
				break;
			case EOnlineKeyValuePairDataType::Float:
			case EOnlineKeyValuePairDataType::Double:
				TypeTag = GameStatsProp_Double;
				break;
			case EOnlineKeyValuePairDataType::Bool:
				TypeTag = GameStatsProp_Bool;
				break;
			default:
				TypeTag = GameStatsProp_String;
				break;
		}

		Keys.Add(Pair.Key);
		Types.Add(TypeTag);
		Values.Add(Pair.Value.ToString());
	}

	Subsystem->GetGooglePlayGamesWrapper().RecordGameStatsEvent(EventName, Keys, Types, Values);
}

void FOnlineGameStatsGooglePlay::RequestUpload()
{
	Subsystem->GetGooglePlayGamesWrapper().RequestGameStatsUpload();
}

FOnlineGameStatsGooglePlayPtr GetGameStatsGooglePlayInterface(IOnlineSubsystem* Subsystem)
{
	if (Subsystem == nullptr || Subsystem->GetSubsystemName() != GOOGLEPLAY_SUBSYSTEM)
	{
		return nullptr;
	}

	return static_cast<FOnlineSubsystemGooglePlay*>(Subsystem)->GetGameStatsGooglePlay();
}
