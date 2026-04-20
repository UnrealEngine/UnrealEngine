// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"
#include "StateTreeExecutionContext.h"

#if WITH_EDITOR
#include "StateTreeNodeBase.h"
#include "StateTreeTypes.h"
#endif

struct FUAFAssetInstance;
struct FBindableValueBase;
struct FBindableDouble;
struct FBindableInt64;
struct FBindableEnum;
struct FBindableName;
struct FBindableBool;
class UScriptStruct;

#if WITH_EDITOR
struct FStateTreeNodeBase;
#endif

namespace UE::UAF::StateTree::ConditionHelpers
{

FUAFAssetInstance* GetVariablesOwner(FStateTreeExecutionContext& Context,
	const TStateTreeExternalDataHandle<FUAFStateTreeContext>& ContextHandle);

// Maps a raw "match" bit through the Equal/NotEqual operator.
bool ApplyEqualityOperator(EUAFEqualityOperator Op, bool bMatch);

#if WITH_EDITOR

// Enforces that every FBindable member marked meta = (RequireBinding) on a
// concrete condition struct has a binding set at compile time. Invoked from
// each subclass's Compile() override; passing StaticStruct() for NodeStruct
// lets the reflection walk cover derived-class members without per-subclass
// wiring.
EDataValidationResult ValidateRequireBindings(const FStateTreeNodeBase* Node,
	const UScriptStruct* NodeStruct, UE::StateTree::ICompileNodeContext& CompileContext);

// Returns a display name for a FBindableValueBase:
// - If bound, returns the binding source name (variable name, sub-property path, or function name).
// - If unbound and bRequireBinding is true, returns "MISSING BINDING" (bold in rich text).
// - If unbound and bRequireBinding is false, returns empty text (caller substitutes a constant value).
FText GetBindableDisplayText(const FBindableValueBase& Bindable, EStateTreeNodeFormatting Formatting,
	bool bRequireBinding = false);

FText GetDoubleDisplayText(const FBindableDouble& Bindable, EStateTreeNodeFormatting Formatting,
	bool bRequireBinding = false);

FText GetInt64DisplayText(const FBindableInt64& Bindable, EStateTreeNodeFormatting Formatting,
	bool bRequireBinding = false);

FText GetEnumDisplayText(const FBindableEnum& Bindable, EStateTreeNodeFormatting Formatting,
	bool bRequireBinding = false);

FText GetNameDisplayText(const FBindableName& Bindable, EStateTreeNodeFormatting Formatting,
	bool bRequireBinding = false);

FText GetBoolDisplayText(const FBindableBool& Bindable, EStateTreeNodeFormatting Formatting,
	bool bRequireBinding = false);

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree::ConditionHelpers
