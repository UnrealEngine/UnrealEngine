// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "InterfaceInstance.h"
#include "Graph/WeakAnimGraphReference.h"
#include "Module/UAFWeakSystemReference.h"
#include "VerseString.h"
#include "VerseValue.h"
#include "IEntitySkeletonModifierImplInterface.generated.h"

namespace verse
{
class modifier_stack;
class modifier;
class listenable;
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

	// Called by modifier(skeleton) implementations when the modifier needs to create its resources
	virtual void OnSkeletonModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Called by modifier(skeleton) stack implementations when the modifier needs to destroy its resources
	virtual void OnSkeletonModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Lazily create the modifier(skeleton)'s UAF graph against the evaluating target's UAF system, if it does not already exist. 
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, const FUAFWeakSystemReference& InSystem) const {}

	// Get the anim graph reference for this modifier(skeleton)
	virtual UE::UAF::FWeakAnimGraphReference GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const = 0;

	// Called when a property has been set in verse on a property contained in a modifier
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const {}

	// Called to handle play
	virtual void HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const {}

	// Called to handle pause
	virtual void HandlePause(TInterfaceInstance<verse::modifier> InModifier) const {}

	// Called to handle setting the current time
	virtual void HandleSetCurrentTime(TInterfaceInstance<verse::modifier> InModifier, double InCurrentTime) const {}
};
