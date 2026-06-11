// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "InterfaceInstance.h"
#include "IVerseModifierImplInterface.generated.h"

namespace verse
{
	class modifier_stack;
	class cancelable;
}

UINTERFACE()
class UVerseModifierImplInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface for native modifiers that have private implementations
// Modifier lifetime callbacks WRT modifier_stacks occur in the following order:
// - BindToStack           Called when a user calls AddModifier, or if the modifier is replicated to a stack
// - OnModifierAdded       Called when a user calls AddModifier, or if the modifier is replicated to a stack. Can be deferred by implementations by
//                         returning false from RequestResourcesReady().
// - OnModifierRemoved     Called when a user calls Cancel() on the modifier's returned cancelable, or if a modifier is replicated as removed from the 
//                         stack. Will not be called if a modifier never received its OnModifierAdded callback (such as in the case of deferral).
// - UnbindFromStack       Called when a user calls Cancel() on the modifier's returned cancelable, or if a modifier is replicated as removed from the 
//                         stack.
class IVerseModifierImplInterface
{
	GENERATED_BODY()

public:
	// Called when a user calls AddModifier, or if the modifier is replicated to a stack.
	// Modifiers may not be added straight away due to dependent resources (e.g. assets or 
	// replicated net objects) not being available at the point of addition. If this is the case, modifier addition is deferred.
	// When resources are ready a bound modifier should call 
	virtual void BindToStack(TNonNullPtr<verse::modifier_stack> InModifierStack, TInterfaceInstance<verse::cancelable> InCancelable) = 0;

	// Called when a user calls AddModifier, or if the modifier is replicated to a stack. Can be deferred by implementations by returning false from
	// RequestResourcesReady().
	// The modifier implementer can choose to defer the add callback (i.e. when OnModifierAdded is called) until it is fully replicated/loaded via 
	// RequestResourcesReady. This does not prevent the Verse modifier being added to the stack, only the implementation from receiving
	// the callback.
	// It is up to the implementer to call NotifyModifierResourcesReady on the stack when its resources are ready.
	virtual void OnModifierAdded() = 0;

	// Called when a user calls Cancel() on the modifier's returned cancelable, or if a modifier is replicated as removed from the 
	// stack. Will not be called if a modifier never received its OnModifierAdded callback (such as in the case of deferral).
	virtual void OnModifierRemoved() = 0;

	// Called when a user calls Cancel() on the modifier's returned cancelable, or if a modifier is replicated as removed from the stack.
	virtual void UnbindFromStack() = 0;

	// Modifiers may not be able to be 'added' straight away due to dependent resources (e.g. assets or replicated net objects) not being available at
	// the point of addition. Returning false here will allow higher-level code (e.g. wrapper modifiers) to reason about whether the call should be 
	// made or deferred.
	// @return true if resources are ready, false if they are not
	virtual bool RequestResourcesReady()
	{
		return true;
	}
};

