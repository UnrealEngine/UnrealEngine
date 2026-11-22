// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "UObject/ObjectPtr.h"

class UClass;
class UScriptStruct;
class UStateTreeEditorData;
class UStateTreeState;
struct FGameplayTag;
struct FGuid;
struct FStateTreeEditorNode;
struct FStateTreeTransition;
enum class EStateTreeBindableStructSource : uint8;
enum class EStateTreeStateType : uint8;
enum class EStateTreeTransitionTrigger : uint8;
enum class EStateTreeTransitionType : uint8;

namespace UE::StateTree::Editor::Private
{

/**
 * Raises a script error and returns true for a node the editor would not let a user add as InKind (Condition is an enter condition).
 * The schema must allow the node's struct, as in the node picker's schema filter and paste, and the kind of node, as in the details panel.
 * Without a schema, any node of the kind's base type is allowed. Blueprint wrapper structs are refused: their class is added with the Blueprint adder.
 */
[[nodiscard]] bool RaiseScriptErrorIfNodeRefused(const UStateTreeEditorData* InEditorData, EStateTreeBindableStructSource InKind, const UScriptStruct* InNodeStruct);

/** As RaiseScriptErrorIfNodeRefused, for a Blueprint node: the class must not be abstract, and the schema must allow it by class. */
[[nodiscard]] bool RaiseScriptErrorIfBlueprintNodeRefused(const UStateTreeEditorData* InEditorData, EStateTreeBindableStructSource InKind, const UClass* InNodeClass);

/**
 * As RaiseScriptErrorIfNodeRefused, for a condition on a transition, also refusing a condition struct without instance data, such as
 * a base condition struct, which the compiler refuses. The schema's struct filter applies, but not AllowEnterConditions, which governs
 * only enter conditions.
 */
[[nodiscard]] bool RaiseScriptErrorIfTransitionConditionRefused(const UStateTreeEditorData* InEditorData, const UScriptStruct* InConditionStruct);

/** As RaiseScriptErrorIfBlueprintNodeRefused, for a Blueprint condition on a transition. */
[[nodiscard]] bool RaiseScriptErrorIfBlueprintTransitionConditionRefused(const UStateTreeEditorData* InEditorData, const UClass* InConditionClass);

/**
 * Raises a script error and returns true for a transition the editor would not let a user make on InState: a trigger or type the
 * editor does not offer, type None on a completion trigger, a Go To State from a state that is not in a tree (including a removed
 * state) or without a target, a target on another type, a target that is not in InState's tree or that cannot be selected, an event
 * tag on a trigger other than On Event, or an On Event transition without one.
 */
[[nodiscard]] bool RaiseScriptErrorIfTransitionRefused(const UStateTreeState& InState, EStateTreeTransitionTrigger InTrigger, EStateTreeTransitionType InType,
	const UStateTreeState* InTargetState, const FGameplayTag& InEventTag);

/** Raises a script error and returns true for a state type the schema does not allow, but only when called from script or Blueprint. */
[[nodiscard]] bool RaiseScriptErrorIfStateTypeRefused(const UStateTreeEditorData* InEditorData, EStateTreeStateType InStateType);

/** How script errors name a state by its path ("state 'Root/Combat'") and the tree an editor data belongs to ("State Tree 'ST_Enemy'"). */
[[nodiscard]] FString GetScriptErrorName(const UStateTreeState& InState);
[[nodiscard]] FString GetScriptErrorName(const UStateTreeEditorData& InEditorData);

/**
 * @return the index of InState in InStates. For None or a state not in the list, raises a script error and returns INDEX_NONE.
 * InRole names what the list holds ("child state", "subtree") and InVerb what the caller does ("move", "remove").
 */
[[nodiscard]] int32 FindStateIndexOrRaiseScriptError(TConstArrayView<TObjectPtr<UStateTreeState>> InStates, const UStateTreeState* InState,
	const TCHAR* InRole, const TCHAR* InVerb, const FString& InOwnerName);

/** @return the index of the node with InNodeID in InNodes. When there is none, raises a script error naming InKind and the owner, and returns INDEX_NONE. */
[[nodiscard]] int32 FindNodeIndexOrRaiseScriptError(TConstArrayView<FStateTreeEditorNode> InNodes, const FGuid& InNodeID,
	EStateTreeBindableStructSource InKind, const FString& InOwnerName);

/** As FindNodeIndexOrRaiseScriptError, for the conditions of a transition. */
[[nodiscard]] int32 FindTransitionConditionIndexOrRaiseScriptError(TConstArrayView<FStateTreeEditorNode> InConditions, const FGuid& InConditionID, const FString& InOwnerName);

/** @return the index of the transition with InTransitionID in InTransitions. When there is none, raises a script error naming the owner, and returns INDEX_NONE. */
[[nodiscard]] int32 FindTransitionIndexOrRaiseScriptError(TConstArrayView<FStateTreeTransition> InTransitions, const FGuid& InTransitionID, const FString& InOwnerName);

/** Raises a script error and returns true when InIndex is not a position among InCount items. InItems names them in the plural ("tasks"). */
[[nodiscard]] bool RaiseScriptErrorIfMoveIndexInvalid(int32 InIndex, int32 InCount, const TCHAR* InItems, const FString& InOwnerName);

}
