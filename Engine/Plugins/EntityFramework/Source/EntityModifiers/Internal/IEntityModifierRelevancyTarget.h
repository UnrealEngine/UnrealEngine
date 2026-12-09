// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "IEntityModifierRelevancyTarget.generated.h"

UINTERFACE()
class UEntityModifierRelevancyTarget : public UInterface
{
	GENERATED_BODY()
};

// Interface for an object that modifiers can be relevant to (e.g. a skeleton modifier stack driving a mesh).
//
// Relevancy is set membership: the target reconciles the set of modifiers reachable from its own contents and
// delivers UEntityModifierBase::OnRelevantWith / OnRemoveRelevantWith from the resulting diff. There is no
// separate relevancy state that can disagree with the target's contents.
//
// Structural change is signalled as an event via InvalidateStructure() rather than polled for.
// UEntityModifierRelevancySubsystem drains the pending set once per frame, before actors tick.
class IEntityModifierRelevancyTarget
{
	GENERATED_BODY()

public:
	// Mark this target's structure as needing reconciliation.
	// Coalesced: repeated calls before the pending reconcile runs are cheap, and calling this from inside a
	// reconcile re-arms for the next tick rather than recursing.
	virtual void InvalidateStructure() = 0;

	// Run this target's pending reconcile. No-op when nothing is pending.
	virtual void ReconcilePendingStructure() = 0;

	// Get the object of this relevancy target, assumed to a networked object that provides relevancy to a modifier
	virtual TObjectPtr<UObject> GetNetRelevantObject() const = 0;

	// Get the type of the value of the modifier_stack corresponding to this target (i.e. the t in modifier_stack(t))
	virtual TObjectPtr<UStruct> GetStructType() const = 0;
};
