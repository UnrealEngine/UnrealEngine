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
struct FGuid;
struct FStateTreeEditorNode;
enum class EStateTreeBindableStructSource : uint8;
enum class EStateTreeStateType : uint8;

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

/** Raises a script error and returns true when InIndex is not a position among InCount items. InItems names them in the plural ("tasks"). */
[[nodiscard]] bool RaiseScriptErrorIfMoveIndexInvalid(int32 InIndex, int32 InCount, const TCHAR* InItems, const FString& InOwnerName);

}
