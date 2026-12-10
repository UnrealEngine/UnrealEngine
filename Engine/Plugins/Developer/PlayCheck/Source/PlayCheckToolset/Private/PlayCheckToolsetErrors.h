// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckPlayers.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlayCheckToolset, Log, All);

namespace UE::PlayCheckToolset
{
	// Fails the tool call with Message. Raised as a script exception on the calling script frame, so the
	// registry reports it as the call's error in every build (UKismetSystemLibrary::RaiseScriptError only
	// logs outside the editor). Every registry call has that frame; a plain C++ call has none, and then
	// this can only log a warning.
	void RaiseToolError(const FString& Message);

	// The players a tool's Players selector names, through the one player resolver: unset or empty is the
	// default player. False, with a tool error, when a number is not playing or nothing is playing at all.
	bool RequirePlayers(const TOptional<TArray<int32>>& Players, TArray<FPlayCheckPlayer>& OutPlayers);

	// Whether a Players selector names more than one player; a number named twice is one player.
	bool NamesSeveralPlayers(const TOptional<TArray<int32>>& Players);

	// RequirePlayers for a tool whose result reports one player's facts: a selector naming several players
	// is refused, asking for one call per player.
	bool RequireOnePlayer(const TOptional<TArray<int32>>& Players, const TCHAR* ToolName, FPlayCheckPlayer& OutPlayer);

	// Every live player a call did not act on, ascending by number, for a result's OtherPlayers.
	TArray<int32> ListOtherPlayers(const TArray<FPlayCheckPlayer>& ActedOn);

	// The world of a player the resolver resolved this tick, which is therefore live.
	UWorld& GetPlayerWorld(const FPlayCheckPlayer& Player);
}
