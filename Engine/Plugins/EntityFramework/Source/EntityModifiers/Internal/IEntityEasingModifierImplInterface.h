// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"
#include "UObject/Interface.h"
#include "IEntityEasingModifierImplInterface.generated.h"

namespace verse
{
class cancelable;
class easing_modifier;
class modifier_stack;
}

UINTERFACE()
class UEntityEasingModifierImplInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface for native easing_modifiers that have private implementations for their type t.
// Implementations are meant to themselves be stateless (hence the const functions). 
// Functions will be called on the CDO. 
// Any required state can be supported by Mass.
class IEntityEasingModifierImplInterface
{
	GENERATED_BODY()

public:
	// Get the modifier stack impl that this type supports (infers the type t in easing_modifier(t))
	// Can be an empty path to apply to stacks that do not have a native impl
	virtual FTopLevelAssetPath GetStackType() const = 0;

	// Called by easing_modifier implementations when the modifier is added to a stack
	virtual void OnEasingModifierAdded(TNonNullPtr<verse::modifier_stack> InModifierStack, TInterfaceInstance<verse::cancelable> InCancelable, TNonNullPtr<verse::easing_modifier> InModifier) const = 0;

	// Called by easing_modifier stack implementations when the modifier is removed from a stack
	virtual void OnEasingModifierRemoved(TNonNullPtr<verse::modifier_stack> InModifierStack, TNonNullPtr<verse::easing_modifier> InModifier) const = 0;
};
