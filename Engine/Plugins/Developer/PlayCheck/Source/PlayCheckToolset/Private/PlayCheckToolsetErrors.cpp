// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckToolsetErrors.h"
#include "Algo/Unique.h"
#include "Engine/World.h"
#include "PlayCheckToolError.h"

DEFINE_LOG_CATEGORY(LogPlayCheckToolset);

namespace UE::PlayCheckToolset
{
	void RaiseToolError(const FString& Message)
	{
		UE::PlayCheckSceneToolset::RaiseToolError(Message);
	}

	bool RequirePlayers(const TOptional<TArray<int32>>& Players, TArray<FPlayCheckPlayer>& OutPlayers)
	{
		const TConstArrayView<int32> Selector = Players.IsSet() ? TConstArrayView<int32>(Players.GetValue()) : TConstArrayView<int32>();
		FString Error;
		if (!UE::PlayCheck::ResolvePlayers(Selector, OutPlayers, Error))
		{
			RaiseToolError(Error);
			return false;
		}
		if (OutPlayers.IsEmpty())
		{
			RaiseToolError(TEXT("Nothing is playing -- start Play In Editor or a -game session first."));
			return false;
		}
		return true;
	}

	bool NamesSeveralPlayers(const TOptional<TArray<int32>>& Players)
	{
		if (!Players.IsSet())
		{
			return false;
		}
		TArray<int32> Numbers = Players.GetValue();
		Numbers.Sort();
		return Algo::Unique(Numbers) > 1;
	}

	bool RequireOnePlayer(const TOptional<TArray<int32>>& Players, const TCHAR* const ToolName, FPlayCheckPlayer& OutPlayer)
	{
		if (NamesSeveralPlayers(Players))
		{
			RaiseToolError(FString::Printf(TEXT("%s reports one player's facts -- call it once per player."), ToolName));
			return false;
		}
		TArray<FPlayCheckPlayer> Resolved;
		if (!RequirePlayers(Players, Resolved))
		{
			return false;
		}
		check(Resolved.Num() == 1);
		OutPlayer = Resolved[0];
		return true;
	}

	TArray<int32> ListOtherPlayers(const TArray<FPlayCheckPlayer>& ActedOn)
	{
		TArray<int32> OtherPlayers;
		for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
		{
			const bool bActedOn = ActedOn.ContainsByPredicate([&LivePlayer](const FPlayCheckPlayer& Candidate) { return Candidate.Number == LivePlayer.Number; });
			if (!bActedOn)
			{
				OtherPlayers.AddUnique(LivePlayer.Number);
			}
		}
		return OtherPlayers;
	}

	UWorld& GetPlayerWorld(const FPlayCheckPlayer& Player)
	{
		UWorld* const World = Player.World.Get();
		check(World);
		return *World;
	}
}
