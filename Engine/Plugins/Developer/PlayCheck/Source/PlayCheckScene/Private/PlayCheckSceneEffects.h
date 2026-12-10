// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneShared.h"
#include "PlayCheckSceneTypes.h"

class AActor;
class UFXSystemComponent;
class UWorld;

// Effects (Niagara and Cascade systems) for snapshots, recordings and CompareWorlds. An effect spawned at a location is
// a component outered to the world, or to WorldSettings when it comes from a pool, so no actor lists it: these walk
// the effect components themselves. Engine types only, so this builds wherever PlayCheckScene does.
namespace UE::PlayCheckScene::Private
{
	/** Calls Visit for each effect component playing in World, whatever its outer. Game thread only. */
	void ForEachPlayingEffect(const UWorld& World, TFunctionRef<void(const UFXSystemComponent&)> Visit);

	/** The effect asset's name (NS_Rocket_Impact), or None. */
	FString EffectAssetName(const UFXSystemComponent& Effect);

	/** The effect asset's path, or empty. */
	FString EffectAssetPath(const UFXSystemComponent& Effect);

	/** The name of the asset at Path (the part after its last . or :), or None for an empty path. */
	FString AssetNameOfPath(const FString& Path);

	/**
	 * Counts per asset, keyed by asset name, or by path for a name two different assets share (/Game/A/Fire and
	 * /Game/B/Fire), so that two assets are never counted as one. Pass every path that will be compared, across worlds too.
	 */
	TMap<FString, int32> CountsByAsset(const TMap<FString, int32>& CountsByPath, const TSet<FString>& AllPaths);

	/** Effects playing in World whose asset name matches Pattern, counted per asset path. */
	TMap<FString, int32> CountPlayingEffectsByPath(const UWorld& World, const FNamePattern& Pattern);

	/**
	 * The gameplay actor the effect belongs to: its owner, else its attach parent's, as for a pooled one parked on
	 * WorldSettings and attached to a weapon. Null for one spawned at a location.
	 */
	const AActor* EffectOwner(const UFXSystemComponent& Effect);

	/** The effects playing in World whose asset name matches Pattern: counted per asset, and the nearest MaxListed described. */
	FPlayCheckSceneEffects DescribeEffects(const UWorld& World, const FNamePattern& Pattern, const FSubject& Subject, int32 MaxListed);
}
