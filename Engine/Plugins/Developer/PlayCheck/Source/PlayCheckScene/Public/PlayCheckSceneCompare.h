// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTypes.h"
#include "Templates/ValueOrError.h"

class UWorld;

/**
 * Per-machine state for multiplayer: the same actors, effects and material parameter collection values in several
 * worlds side by side (the PIE host and each client run in one process, one world each), so a difference between
 * machines, such as a wrong team colour on one client or an effect played twice, is one call to find.
 */
namespace UE::PlayCheckScene
{
	/**
	 * Compares the matching actors of several worlds. An actor's copies are tied together by its network id when it is
	 * replicated, by its level path when it is placed in the level, and not at all when only its own world spawned it.
	 * Fails with a message when a world does not resolve, the query is invalid or a collection does not load.
	 */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneComparison, FString> CompareWorlds(const FPlayCheckSceneCompareQuery& Query);

	/** Every parameter of a material parameter collection (by asset path) as World renders it, with the asset's defaults. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneCollectionValues, FString> ReadMaterialCollection(UWorld& World, const FString& CollectionPath);
}
