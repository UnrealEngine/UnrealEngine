// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"
#include "UObject/Interface.h"
#include "IEntityEasingModifierImplInterface.generated.h"

struct FEntityModifierContext;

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
	// Get the value type t (in easing_modifier(t)) that this impl handles, as the class path of the token
	// passed through Evaluate (e.g. verse::skeleton for the skeleton impl). Used to resolve the impl by
	// introspecting the FVerseValue threaded through the Evaluate fold, with no dependency on the owning
	// stack - the token already carries t.
	virtual FTopLevelAssetPath GetValueType() const = 0;

	// Destroy any easing modifier resources
	virtual void OnEasingModifierDestroy(TNonNullPtr<verse::easing_modifier> InModifier) const = 0;

	// Custom Evaluate pass of the eased modifier for its type t.
	virtual void CustomEvaluate(TNonNullPtr<verse::easing_modifier> InModifier, const FEntityModifierContext& InContext) const = 0;
};
