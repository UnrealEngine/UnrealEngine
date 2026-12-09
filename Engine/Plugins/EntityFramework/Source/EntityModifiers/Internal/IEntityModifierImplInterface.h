// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterfaceInstance.h"
#include "UObject/Interface.h"
#include "IEntityModifierImplInterface.generated.h"

struct FEntityModifierContext;
class IEntityModifierRelevancyTarget;

namespace verse
{
class modifier;
class cancelable;
class easing_modifier;
class modifier_stack;
}

UINTERFACE(MinimalAPI)
class UEntityModifierImplInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface for native modifiers that have private implementations for their type t.
// Implementations are meant to themselves be stateless (hence the const functions). 
// Functions will be called on the CDO. 
// Any required state can be supported by Mass.
class IEntityModifierImplInterface
{
	GENERATED_BODY()

public:
	// Get the class path of the implementing type that this impl handles (i.e. the class that implements modifier(t)).
	virtual TNotNull<UClass*> GetModifierType() const = 0;

	// Get the struct type of the parameter type that this impl handles (i.e. the t that in modifier(t)).
	virtual TNotNull<UStruct*> GetValueType() const = 0;

	// Any additional implementation key, used do differentiate things like different skeletal_animations
	virtual UClass* GetImplType() const { return nullptr; }

	// Called by modifier implementations when the modifier needs to create its resources
	virtual void OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Called by modifier implementations when the modifier needs to destroy its resources
	virtual void OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const = 0;
	
	// Called when a modifier is made relevant to a target
	virtual void OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const {}

	// Called when a modifier is made non-relevant to a target
	virtual void OnRemoveRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const {}
};
