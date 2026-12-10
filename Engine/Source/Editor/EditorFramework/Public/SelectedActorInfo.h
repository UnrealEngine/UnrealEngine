// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UClass;
class ULevel;
class UWorld;

/** Summary of the editor's current actor selection. Relocated here from UnrealEd's AssetSelection.h so that
 *  lower-level editor UI modules (e.g. PropertyEditor) can use the type without depending on UnrealEd. */
struct FSelectedActorInfo
{
	/** String representing the selected class */
	FString SelectionStr;
	/** The selected class type */
	UClass* SelectionClass;
	/** The level that is shared between all actors, or NULL if selected actors aren't in the same level */
	ULevel* SharedLevel;
	/** The world that is shared between all actors, or NULL if selected actors aren't in the same level */
	UWorld* SharedWorld;
	/** How many are selected */
	uint32 NumSelected;
	/** How many nav points are selected */
	uint32 NumNavPoints;
	/** The number of selected actors that arent in a group */
	uint32 NumSelectedUngroupedActors;
	/** Number of properties of selected actors that are not yet propagated from the simulation world to the editor world */
	uint32 NumSimulationChanges;
	/** We have at least one actor that is attached to something */
	uint32 bHaveAttachedActor:1;
	/** Are all the selected actors the same type */
	uint32 bAllSelectedActorsOfSameType:1;
	/** Are all the selected actors brushes */
	uint32 bAllSelectedAreBrushes:1;
	/** true if a locked group is selected */
	uint32 bHaveSelectedLockedGroup:1;
	/** true if an unlocked group is selected */
	uint32 bHaveSelectedUnlockedGroup:1;
	/** true if a sub-group is selected */
	uint32 bHaveSelectedSubGroup:1;
	/** true if all selected actors belong to the same level */
	uint32 bSelectedActorsBelongToSameLevel:1;
	/** true if all selected actors belong to the current level */
	uint32 bAllSelectedActorsBelongToCurrentLevel:1;
	/** true if all selected actors belong to the same world */
	uint32 bAllSelectedActorsBelongToSameWorld:1;
	/** true if all selected actors have collision models */
	uint32 bAllSelectedStaticMeshesHaveCollisionModels:1;
	/** true if a brush is in the selection */
	uint32 bHaveBrush:1;
	/** true if there is a bsp brush in the selection */
	uint32 bHaveBSPBrush:1;
	/** true if a volume brush is in the selection */
	uint32 bHaveVolume:1;
	/** true if a builder brush is in the selection */
	uint32 bHaveBuilderBrush:1;
	/** true if an actor in the selection has a static mesh component */
	uint32 bHaveStaticMeshComponent:1;
	/** true if an actor in the selection is a static mesh*/
	uint32 bHaveStaticMesh:1;
	/** true if an actor in the selection is a light */
	uint32 bHaveLight:1;
	/** true if an actor in the selection is a pawn */
	uint32 bHavePawn:1;
	/** true if an actor in the selection is a skeletal mesh */
	uint32 bHaveSkeletalMesh:1;
	/** true if an actor in the selection is an emitter */
	uint32 bHaveEmitter:1;
	/** true if an actor in the selection is hidden */
	uint32 bHaveHidden:1;
	/** true if a landscape is in the selection */
	uint32 bHaveLandscape:1;
	/** true if an experimental actor (or actor containing such a component) is selected */
	uint32 bHaveExperimentalClass:1;
	/** true if an early access actor (or actor containing such a component) is selected */
	uint32 bHaveEarlyAccessClass:1;
	/** true if an actor in the selection has an override for the asset it browses to in the Content Browser*/
	uint32 bHaveBrowseOverride:1;

	FSelectedActorInfo()
		: SelectionClass(NULL)
		, SharedLevel(NULL)
		, SharedWorld(NULL)
		, NumSelected(0)
		, NumNavPoints(0)
		, NumSelectedUngroupedActors(0)
		, NumSimulationChanges(0)
		, bHaveAttachedActor(false)
		, bAllSelectedActorsOfSameType(true)
		, bAllSelectedAreBrushes(false)
		, bHaveSelectedLockedGroup(false)
		, bHaveSelectedUnlockedGroup(false)
		, bHaveSelectedSubGroup(false)
		, bSelectedActorsBelongToSameLevel(true)
		, bAllSelectedActorsBelongToCurrentLevel(true)
		, bAllSelectedActorsBelongToSameWorld(true)
		, bAllSelectedStaticMeshesHaveCollisionModels(true)
		, bHaveBrush(false)
		, bHaveBSPBrush(false)
		, bHaveVolume(false)
		, bHaveBuilderBrush(false)
		, bHaveStaticMeshComponent(false)
		, bHaveStaticMesh(false)
		, bHaveLight(false)
		, bHavePawn(false)
		, bHaveSkeletalMesh(false)
		, bHaveEmitter(false)
		, bHaveHidden(false)
		, bHaveLandscape(false)
		, bHaveExperimentalClass(false)
		, bHaveEarlyAccessClass(false)
		, bHaveBrowseOverride(false)
	{
	}

	/**
	 * @return true if the selection set has an actor that can be converted to a different actor
	 */
	bool HasConvertableAsset() const
	{
		return NumSelected && !bHaveBuilderBrush;
	}
};
