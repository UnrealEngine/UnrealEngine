// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

/**
 * The engine side of the page's ready contract (Build/Web/contract/host-contract.json).
 * By default the engine sends its ready signal itself (web.ReadyRule); a game with more to do first holds it, or turns
 * the rule off and calls MarkReady. A game that lifts the cover on its own signal calls ExpectGameReady, then MarkGameReady.
 */
class WASMPAGE_API FWasmPageBridge
{
public:
	/** Sends the engine's ready signal (ue-ready, UE_RUN READY) once; later calls do nothing. Game thread. */
	static void MarkReady();

	/** True once the engine's ready signal went out. */
	static bool IsReady();

	/** Keeps the default ready rule from firing until every hold is released. Game thread. */
	static void HoldReady(FName Reason);
	static void ReleaseReady(FName Reason);

	/** Tells the page the game sends its own ready signal. Call before the engine's ready signal. */
	static void ExpectGameReady();

	/** The game's own ready signal (ue-game-ready, UE_RUN GAME_READY). */
	static void MarkGameReady();
};
