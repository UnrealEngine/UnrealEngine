// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Logging/LogMacros.h"

namespace verse
{
	class entity;
	class component;
}

class USceneGraphSettings;

// Set of utilities to ease the scene graph analytics creation
namespace SceneGraphAnalyticsUtils
{
	DECLARE_LOG_CATEGORY_EXTERN(LogSceneGraphAnalyticsUtilsSubsystem, Log, All);
	
	// Checks if an entity is in the scene checking if it has a level_entity
	ENTITYLEVEL_API bool IsEntityInScene(const verse::entity* Entity);

	// Checks if the entity is the root of its hierarchy
	ENTITYLEVEL_API bool IsTopLevelEntity(const verse::entity* Entity);

	// Checks if an entity comes from a Blueprint
	ENTITYLEVEL_API bool IsEntityABlueprint(verse::entity* Entity);

	// Checks if an entity comes from the default verse::entity
	ENTITYLEVEL_API bool IsEntityADefaultEntity(verse::entity* Entity);

	// Checks if a component is on the scene checking if its entity has a level_entity
	ENTITYLEVEL_API bool IsComponentInScene(const verse::component* Component);

	// Checks if the given Scene Graph class is under an allowed domain
	ENTITYLEVEL_API bool IsSceneGraphClassDomainOnAllowedList(const UClass* SceneGraphClass, const USceneGraphSettings* SceneGraphSettings);

	// Checks if given a Scene Graph entity class, should we skip this entity for analytics
	ENTITYLEVEL_API bool ShouldSkipSceneGraphEntity(const UClass* SceneGraphEntityClass, const USceneGraphSettings* SceneGraphSettings);
	
	// Checks if given a Scene Graph component class, should we skip this component for analytics
	ENTITYLEVEL_API bool ShouldSkipSceneGraphComponent(const UClass* SceneGraphComponentClass, const USceneGraphSettings* SceneGraphSettings);

	// Get the verse path formatted ready to use on the telemetry
	ENTITYLEVEL_API FString GetVersePathForTelemetry(verse::entity* Entity);
	ENTITYLEVEL_API FString GetVersePathForTelemetry(const verse::component* Component);
	ENTITYLEVEL_API FString GetVersePathForTelemetry(UClass* Class);

	// Given a verse Component, it will return nullptr if the Component is already a verse::component or the corresponding
	// class otherwise
	ENTITYLEVEL_API UClass* GetNearestEpicComponentParent(const verse::component* Component, const USceneGraphSettings* SceneGraphSettings);

	// Returns the nearest epic parent entity
	ENTITYLEVEL_API UClass* GetNearestEpicEntityParent(const verse::entity* Entity, const USceneGraphSettings* SceneGraphSettings);
	ENTITYLEVEL_API UClass* GetNearestEpicEntityParent(UClass* SceneGraphEntityClass, const USceneGraphSettings* SceneGraphSettings);
}
