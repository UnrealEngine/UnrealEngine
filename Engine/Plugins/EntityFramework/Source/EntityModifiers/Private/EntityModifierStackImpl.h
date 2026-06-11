// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseModifierStack.h"
#include "VerseModifierStackImpl.h"
#include "EntityModifierStackImpl.generated.h"

#define UE_API ENTITYMODIFIERS_API

// Base implementation for modifier stacks that live on Scene Graph components/entities 
UCLASS(MinimalAPI, Abstract)
class UEntityModifierStackImpl : public UVerseModifierStackImpl
{
	GENERATED_BODY()

public:
	// Called by component owners of modifier stacks to indicate a component was added to a world
	UE_API virtual void OnAddedToWorld();

	// Called by component owners of modifier stacks to indicate a component was removed from a world
	UE_API virtual void OnRemoveFromWorld();

	// Called by component owners of modifier stacks to indicate a component began its simulation
	UE_API virtual void OnBeginSimulation();

	// Called by component owners of modifier stacks to indicate a component ended its simulation
	UE_API virtual void OnEndSimulation();

private:
	// Adds replicated data for any initial entries in the stack
	void AddInitialEntriesReplicatedData();

protected:
	// Notifies the stack that initial entries were added
	UE_API void NotifyInitialEntriesAdded();

	// Notifies the stack that initial entries were removed
	UE_API void NotifyInitialEntriesRemoved();

	// Adds replicated data for an entry
	UE_API void AddReplicatedData(const FVerseModifierStackEntry& InEntry) const;

	// Removes replicated data for an entry
	UE_API void RemoveReplicatedData(const FVerseModifierStackEntry& InEntry) const;

	// Calls BeginSimulation on the entry if it is a UEntityModifierBase
	UE_API void BeginSimulationForEntry(const FVerseModifierStackEntry& InEntry) const;

	// Calls EndSimulation on the entry if it is a UEntityModifierBase
	UE_API void EndSimulationForEntry(const FVerseModifierStackEntry& InEntry) const;
};

#undef UE_API