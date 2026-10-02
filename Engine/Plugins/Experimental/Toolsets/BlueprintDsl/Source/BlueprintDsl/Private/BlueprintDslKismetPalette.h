// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UBlueprint;
class UBlueprintNodeSpawner;
class UClass;
class UEdGraph;
class UEdGraphNode;
class UFunction;
class UK2Node;

/**
 * Type-id derivation, palette listing, and creation share the same space-stripped
 * `Category|Name` identity.
 */
namespace UE::GraphDsl::Kismet
{
	FString NodeTypeId(const FText& Category, const FText& Name);

	void ListAvailableNodeTypes(UEdGraph* Graph, UBlueprint* Blueprint, TArray<FString>& Out);

	// Returns the palette id that recreates Node, or a `Category|Title` fallback.
	FString CreationNameForNode(UEdGraph* Graph, UBlueprint* Blueprint, UEdGraphNode* Node);

	FString FunctionTypeId(const UFunction& Function, UBlueprint* Blueprint);

	// Creates an exact type-id match from the palette; member references never route here.
	UEdGraphNode* CreateFromTypeId(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
		FVector2D Location);

	void HandleNodeSpawned(UBlueprint* Blueprint, UK2Node* Node);

	/** The registered spawner that binds Function to a node kind other than a plain call (an
	 *  async task factory, for example), or null. Identity stays the function; only the node
	 *  class comes from the registration. NodeClass, when set, requires an exact class match;
	 *  when unset, ties across several node kinds break by class name, deterministically. */
	UBlueprintNodeSpawner* FindFactorySpawner(const UFunction* Function, const UClass* NodeClass = nullptr);

	/** How many non-call node kinds the registry binds Function to. Raise spells a factory
	 *  reference only when this is exactly one, because the reference cannot carry the class. */
	int32 FactorySpawnerCount(const UFunction* Function);

	/** The registered action that spawns an event named EventName over Function's parameters (a
	 *  gameplay cue tag, for example), usable in Graph, or null. The registration carries the node
	 *  subclass, which a plain event node cannot stand in for. */
	UBlueprintNodeSpawner* FindSignatureEventSpawner(UEdGraph* Graph, UBlueprint* Blueprint,
		const UFunction* Function, const FString& EventName);

	// Game-thread-only palette and standard-macro caches.
	namespace Palette
	{
		const TMap<FString, FString>& GetMacros(UEdGraph* Graph, UBlueprint* Blueprint);

		/** Every available type id for the graph (cached; rebuilt when the Blueprint's
		 *  structure signature changes). */
		const TArray<FString>& GetTypeIds(UEdGraph* Graph, UBlueprint* Blueprint);

		/** The correctly-cased type id via case-insensitive lookup over macros + the cached
		 *  listing; the input spelling when nothing matches. */
		FString Canonicalize(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId);

		void Filter(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeIdFilter,
			TArray<FString>& Out);
	}
}
