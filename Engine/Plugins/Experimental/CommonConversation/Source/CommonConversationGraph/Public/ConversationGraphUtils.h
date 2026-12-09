// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Misc/NotNull.h"

class UConversationGraphNode;
class UEdGraphNode;
enum class EConversationEntryTagResolution : uint8;
struct FConversationEntryTagProvider;

#define UE_API COMMONCONVERSATIONGRAPH_API

/** Graph rules shared by the editor's Slate widgets and the editing subsystem. */
namespace UE::ConversationGraph
{

	/** Splits search text into the space-separated tokens MatchesSearchTokens takes, as the Find tab does. */
	UE_API TArray<FString> TokenizeSearchText(const FString& SearchText);

	/** The text the Find tab searches for a node: list-view title, class name and comment, spaces removed. */
	UE_API FString GetSearchString(const UEdGraphNode& Node);

	/** Whether SearchString contains every token, case-insensitively. False for an empty token list. */
	UE_API bool MatchesSearchTokens(TConstArrayView<FString> Tokens, const FString& SearchString);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnBreakpointChanged, TNotNull<UConversationGraphNode*>);

	/** Fires after a breakpoint flag on a graph node changed, whoever changed it; the editor's debugger keeps its active set from it. */
	UE_API FOnBreakpointChanged& OnBreakpointChanged();

	/** Whether the node carries a breakpoint, enabled or disabled. */
	UE_API bool HasBreakpoint(const UConversationGraphNode& Node);
	/** Whether the node carries a breakpoint and it is enabled. */
	UE_API bool HasEnabledBreakpoint(const UConversationGraphNode& Node);

	/**
	 * Adds the breakpoint, or enables or disables the one the node has; a call that changes nothing fires nothing.
	 * The flags are transient: not saved, not transacted.
	 */
	UE_API void SetBreakpoint(UConversationGraphNode& Node, bool bEnabled);
	/** Clears the node's breakpoint; a node without one is left alone and fires nothing. */
	UE_API void RemoveBreakpoint(UConversationGraphNode& Node);

	/**
	 * The decision table behind UConversationEditingSubsystem::ResolveEntryTag over the tag's provider rows: no rows,
	 * NoProvider; no active row, NoActiveProvider; an active row loaded with destinations, Resolves; an active row not
	 * loaded, ProvidersNotLoaded; an active row compiled out of date, ProvidersCompiledOutOfDate; else NoOutgoingLink.
	 */
	UE_API EConversationEntryTagResolution ComputeEntryTagResolution(TConstArrayView<FConversationEntryTagProvider> Providers);

}

#undef UE_API
