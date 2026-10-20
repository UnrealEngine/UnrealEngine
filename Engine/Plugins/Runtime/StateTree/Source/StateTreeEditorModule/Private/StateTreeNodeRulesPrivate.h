// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UClass;
class UScriptStruct;
class UStateTreeEditorData;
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

}
