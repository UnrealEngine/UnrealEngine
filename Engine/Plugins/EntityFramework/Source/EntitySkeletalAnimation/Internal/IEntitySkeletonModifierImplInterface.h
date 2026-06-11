// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "InterfaceInstance.h"
#include "Graph/WeakAnimGraphReference.h"
#include "VerseString.h"
#include "VerseValue.h"
#include "IEntitySkeletonModifierImplInterface.generated.h"

namespace verse
{
class modifier_stack;
class modifier;
}

UINTERFACE()
class UEntitySkeletonModifierImplInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface for native modifier(skeleton)s that have private implementations.
// Implementations are meant to themselves be stateless (hence the const functions). 
// Functions will be called on the CDO. 
// Any required state can be supported by Mass.
class IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

public:
	// Get the Verse class key that this impl supports
	// e.g. animation_sequence::StaticClass()->GetClassPathName() for asset-supporting impls
	// e.g. easing_modifier::StaticClass()->GetClassPathName() for modifier-supporting impls
	virtual FTopLevelAssetPath GetClassKeyType() const = 0;

	// Called by modifier(skeleton) implementations when the modifier is first added to a world
	virtual void OnSkeletonModifierBindToWorld(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Called by modifier(skeleton) stack implementations when the modifier is removed from a world
	virtual void OnSkeletonModifierUnbindFromWorld(TInterfaceInstance<verse::modifier> InModifier) const = 0;
	
	// Called by modifier(skeleton) implementations when the modifier is added to a stack
	virtual void OnSkeletonModifierAdded(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const = 0;

	// Called by modifier(skeleton) stack implementations when the modifier is removed from a stack
	virtual void OnSkeletonModifierRemoved(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const = 0;

	// Get the anim graph reference for this modifier(skeleton)
	virtual UE::UAF::FWeakAnimGraphReference GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Get the lifetime of this modifier(skeleton)
	virtual TOptional<double> GetLifetime(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Called when a property has been set in verse on a property contained in a modifier
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const = 0;
};
