// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class UBlueprint;
class UClass;
class UEdGraph;
class ULevel;

// Which Blueprint classes and graphs the Blueprint Graph DSL serves.
namespace UE::BlueprintDsl
{
	/** Whether the dialect serves Blueprints of this class: exactly UBlueprint or ULevelScriptBlueprint,
	 *  or one of the listed subclasses whose graphs are plain K2 script, and the Animation Blueprint, of which only the K2 graphs are served. */
	bool IsServedBlueprintClass(const UClass* BlueprintClass);

	// The resolved allowlist roots; a class whose plugin is not loaded is absent.
	TArray<UClass*> GetServedBlueprintClasses();

	// User-facing names of the served classes whose plugins are loaded, "Blueprint" first.
	TArray<FString> GetServedBlueprintClassDisplayNames();

	// The top-level graphs: event graph pages, function graphs, and implemented interface graphs.
	TArray<UEdGraph*> GetTopLevelGraphs(const UBlueprint& Blueprint);

	// Whether Graph is one of Blueprint's top-level graphs and uses exactly the K2 schema or a listed K2 subclass schema.
	bool IsServedGraph(const UBlueprint& Blueprint, const UEdGraph& Graph);

	// Whether Level is the editor world's persistent level or one of its loaded streaming levels.
	bool IsLevelOpenInEditor(const ULevel* Level);

	namespace Private
	{
		// While in scope, IsLevelOpenInEditor also treats Level as open.
		class FScopedOpenLevelOverride
		{
		public:
			explicit FScopedOpenLevelOverride(const ULevel* Level);
			~FScopedOpenLevelOverride();

			FScopedOpenLevelOverride(const FScopedOpenLevelOverride&) = delete;
			FScopedOpenLevelOverride& operator=(const FScopedOpenLevelOverride&) = delete;

		private:
			const ULevel* PreviousLevel = nullptr;
		};
	}
}
