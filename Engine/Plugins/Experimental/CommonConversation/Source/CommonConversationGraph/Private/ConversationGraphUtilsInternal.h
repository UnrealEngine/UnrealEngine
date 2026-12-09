// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Templates/Function.h"

class UClass;
class UConversationDatabase;
class UConversationGraphNode;
class UEdGraphNode;
class UEdGraphPin;
struct FAssetData;
struct FGraphNodeClassData;
struct FGraphNodeClassHelper;

/**
 * Graph walks, asset gathers and compiled-data checks for the compiler, the schema and the editing subsystem; module-internal.
 * The compiler does not use the ForEach*ConversationNode walks: they mirror its own
 * (FConversationCompiler::ForeachConnectedOutgoingConversationNode), so a change to one belongs in the other.
 */
namespace UE::ConversationGraph
{
	/**
	 * Visits every Conversation node an output pin links to, in link order, following reroute nodes as the compiler does.
	 * Unlike the compiler's walk, a reroute node already on the current path is skipped, so a reroute cycle terminates;
	 * a reroute node reached again through a different path is expanded again.
	 */
	void ForEachOutgoingConversationNode(const UEdGraphPin& Pin, TFunctionRef<void(UConversationGraphNode*)> Visitor);

	/**
	 * ForEachOutgoingConversationNode in the compiled OutputConnections order: the pin's direct links
	 * sorted by their node's X position, a reroute node among them expanded in link order.
	 *
	 *            *
	 *           /|\
	 *          / | \
	 *         *  C  D
	 *        / \
	 *       /   \
	 *      /     \
	 *     /       \
	 *    A         B
	 *
	 * yields A B C D.
	 */
	void ForEachOutgoingConversationNodeSorted(const UEdGraphPin& Pin, TFunctionRef<void(UConversationGraphNode*)> Visitor);

	/**
	 * Visits every Conversation node whose output links lead to an input pin, in link order, following reroute nodes
	 * backwards with the per-path rule of ForEachOutgoingConversationNode, so a node reached by two routes is listed
	 * the same number of times from either end.
	 */
	void ForEachIncomingConversationNode(const UEdGraphPin& Pin, TFunctionRef<void(UConversationGraphNode*)> Visitor);

	/**
	 * Whether Target is reachable from Start through output links, reroute nodes included; true when Start is Target.
	 * With Within, the walk past Start enters only nodes in it; without, every link is followed.
	 * The walk tests for Target, not for revisits, so a node reached by two paths is not taken for a cycle.
	 */
	bool ReachesThroughOutputs(const UEdGraphNode& Start, const UEdGraphNode& Target, const TSet<UEdGraphNode*>* Within = nullptr);

	/** The editor's cache of Conversation node classes, native and Blueprint, built on first use. */
	FGraphNodeClassHelper& GetConversationClassCache();

	/**
	 * The classes the editor's add menus offer under BaseClass: the class cache's concrete, non-deprecated subclasses
	 * that the project's node class permissions allow. A Blueprint class is listed without being loaded.
	 */
	TArray<FGraphNodeClassData> GatherPlaceableNodeClasses(const UClass* BaseClass);

	/**
	 * Calls Visitor for every Conversation Database asset (subclasses included) the asset registry knows and the user
	 * can see in the content browser (visible folder, allowed path; read-only ones included). Nothing is loaded. Call
	 * only when the registry is not gathering.
	 */
	void ForEachVisibleDatabaseAsset(TFunctionRef<void(const FAssetData&)> Visitor);

	/**
	 * Whether a database asset's compiled data is older than the current compiler; a missing or unset version counts.
	 * Read from the registry tag, which reflects the in-memory object for a loaded database rather than its saved file.
	 */
	bool IsCompiledDataOutOfDate(const FAssetData& Database);

	/** Of the given database assets, those IsCompiledDataOutOfDate reports. */
	TArray<FAssetData> FilterOutOfDate(TArrayView<const FAssetData> Databases);

	/**
	 * Recompiles the database from its source graphs: each Conversation graph gets its load-time refresh and its compile;
	 * a database with no Conversation graph gets a bare RebuildBank. Opens no transaction and calls no Modify: the caller
	 * frames it as it needs.
	 */
	void RecompileFromSourceGraphs(UConversationDatabase& ConversationAsset);
}
