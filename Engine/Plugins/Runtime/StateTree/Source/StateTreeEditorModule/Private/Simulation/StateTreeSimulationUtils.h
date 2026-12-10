// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StateTreeStatePath.h"
#include "StateTreeTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UStateTree;
struct FStateTreeReadOnlyExecutionContext;

namespace UE::StateTree::Editor::Simulation
{

/** Single active state within a simulation frame. */
struct FActiveState
{
	/** ID of this state within the StateTree asset. */
	FGuid StateID;

	/** Handle of this state within the StateTree asset. */
	FStateTreeStateHandle StateHandle;
};

/** Runtime snapshot of a single execution frame. */
struct FActiveFrame
{
	/** Unique identifier for this frame. Used as the key for FActiveState::FrameID lookups. */
	UE::StateTree::FActiveFrameID FrameID;

	/** StateTree asset driving this frame. */
	TWeakObjectPtr<const UStateTree> StateTree;

	/** GUID of the root state of this frame. */
	FGuid RootStateID;

	/** Handle of the root state of this frame. */
	FStateTreeStateHandle RootStateHandle;

	/** The active states of this frame.*/
	TArray<FActiveState> ActiveStates;
};

/** One node of an active state. */
struct FActiveNode
{
	/** StateTree asset owning the node. */
	TWeakObjectPtr<const UStateTree> StateTree;
	/** ID of the node. */
	FGuid NodeID;

	bool operator==(const FActiveNode& Other) const = default;
};

/** Delegate used by an active state tree asset. */
struct FActiveDelegateDispatcher
{
	TWeakObjectPtr<const UStateTree> StateTree;
	FStateTreeDelegateDispatcher DelegateDispatcher;
	bool operator==(const FActiveDelegateDispatcher& Other) const = default;
};

/** Gathers the event descriptors the states can react to. */
TArray<FCompactEventDesc> GatherActiveStateEvents(const TArrayView<const FActiveFrame> Items);

/** Gathers the delegate dispatchers the states can react to. */
TArray<FActiveDelegateDispatcher> GatherActiveStateDelegateListeners(const TArrayView<const FActiveFrame> Items);

/** Returns the display name of the node (condition, task, …). */
FText GetNodeName(const FActiveNode& Node);

/** Builds the "Root/Parent/State" slash-separated path for a state handle. */
FString BuildStatePath(const UStateTree* StateTree, FStateTreeStateHandle Handle);

/** Builds a one-line description of a condition node. */
FText GetPendingConditionDescription(const FActiveNode& Node);

} //namespace UE::StateTree::Editor::Simulation
