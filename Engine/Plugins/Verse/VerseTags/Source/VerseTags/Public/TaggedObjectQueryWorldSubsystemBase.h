// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "Subsystems/WorldSubsystem.h"

#include "TaggedObjectQueryWorldSubsystemBase.generated.h"

#define UE_API VERSETAGS_API

class UVerseTagMarkupComponent;

namespace TagQueryUtils
{
	// FORT-687867: This should not exist, it has to be removed. We should never try to get an actor from the execution context.
	// When this is removed we can remove the Owner from the ContentScope
	// Utility function which tries to obtain an AActor from the active execution context content scope.
	VERSETAGS_API const AActor* GetActorFromActiveVerseExecutionContentScope();
}

// The Tag Query World Subsystem keeps track of the authored tags of tagged objects spawned in the world.
// Actors that migrate to entity-backed tags unregister from here, so an actor is only ever in one of the two
// indices. See VerseTagEntityBacking.h.
UCLASS(MinimalAPI, Abstract)
class UTaggedObjectQueryWorldSubsystemBase : public UWorldSubsystem
{
	GENERATED_BODY()

public:

	static UE_API UTaggedObjectQueryWorldSubsystemBase* GetFromWorld(const UWorld* World);

	// Called on InitializeComponent to add a markup component's authored tags to the TaggedObjects map
	virtual void RegisterObjectWithTags(UVerseTagMarkupComponent* TaggedObject) {};

	// Called on Remove, and on migration to entity-backed tags, to remove a markup component from the
	// TaggedObjects map
	virtual void UnregisterObjectWithTags(UVerseTagMarkupComponent* TaggedObject) PURE_VIRTUAL(UTaggedObjectQueryWorldSubsystemBase::UnregisterObjectWithTags, );

	// Return objects that have a specific tag. Matching expands parent tag types; callers apply any further
	// filtering themselves.
	virtual void FindObjectsWithTag(const FVerseTagTypeInfo& RequiredTag, const AActor* QueryingActor, TArray<UObject*>& OutObjects) PURE_VIRTUAL(UTaggedObjectQueryWorldSubsystemBase::FindObjectsWithTag, );
};

#undef UE_API
