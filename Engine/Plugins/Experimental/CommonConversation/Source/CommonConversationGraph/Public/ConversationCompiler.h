// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

#define UE_API COMMONCONVERSATIONGRAPH_API

class FName;
class FString;
template <typename FuncType> class TFunctionRef;
struct FConversationEntryList;
struct FGameplayTag;
struct FGameplayTagContainer;
struct FGuid;

class UConversationGraphNode;
class UConversationGraph;
class UConversationDatabase;
class UEdGraphPin;

class FConversationCompiler
{
public:
	static UE_API int32 GetNumGraphs(UConversationDatabase* ConversationAsset);
	static UE_API UConversationGraph* GetGraphFromBank(UConversationDatabase* ConversationAsset, int32 Index);
	static UE_API void RebuildBank(UConversationDatabase* ConversationAsset);
	static UE_API UConversationGraph* AddNewGraph(UConversationDatabase* ConversationAsset, const FString& DesiredName);

	static UE_API int32 GetCompilerVersion();

	/** Version of the compiler that produced the database's compiled data; INDEX_NONE for a database never compiled. */
	static UE_API int32 GetCompiledVersion(const UConversationDatabase& ConversationAsset);

	/** The name of the database's compiler version property, which is also its asset registry tag. */
	static UE_API FName GetCompilerVersionTagName();

	/** The PIE-begin scan: every Conversation Database primary asset that is out of date is recompiled, with a prompt to save. */
	static UE_API void ScanAndRecompileOutOfDateCompiledConversations();

	/** The compiled entry list, as of the database's last compile. */
	static UE_API TConstArrayView<FConversationEntryList> GetEntryTags(const UConversationDatabase& ConversationAsset);

	/** The compiled exit tags: the remote entry tags of the database's reachable link nodes, as of its last compile. */
	static UE_API const FGameplayTagContainer& GetExitTags(const UConversationDatabase& ConversationAsset);

	/**
	 * The nodes a conversation started at EntryTag picks its first node from: the output connections of the entry points
	 * compiled for (EntryTag, EntryIdentifier). Empty for an unknown pair.
	 */
	static UE_API TArray<FGuid> GetEntryDestinationGuids(const UConversationDatabase& ConversationAsset, FGameplayTag EntryTag
		, const FString& EntryIdentifier);

private:
	FConversationCompiler() {}

	// Creates a new graph but does not add it
	static UE_API UConversationGraph* CreateNewGraph(UConversationDatabase* ConversationAsset, FName GraphName);

	// Skips over knots.
	static UE_API void ForeachConnectedOutgoingConversationNode(UEdGraphPin* Pin, TFunctionRef<void(UConversationGraphNode*)> Predicate);

	/**
	 * Functions similarly to ForeachConnectedOutgoingConversationNode but visits nodes based on their left to right order
	 * 
	 * Knots are visited in depth-first order such that a graph like the following results in the order A B C D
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
	 */
	static UE_API void ForeachConnectedOutgoingConversationNodeSorted(UEdGraphPin* Pin, TFunctionRef<void(UConversationGraphNode*)> Predicate);
};

#undef UE_API
