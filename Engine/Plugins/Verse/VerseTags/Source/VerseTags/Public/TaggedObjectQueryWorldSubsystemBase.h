// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "Subsystems/WorldSubsystem.h"

#include "TaggedObjectQueryWorldSubsystemBase.generated.h"

#define UE_API VERSETAGS_API

USTRUCT()
struct FTaggedObjectFinderEntry
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditDefaultsOnly, Category = TaggedObject)
	FVerseTagTypeInfoContainer RequiredTags;

	UPROPERTY(EditDefaultsOnly, Category = TaggedObject)
	FVerseTagTypeInfoContainer PreferredTags;

	UPROPERTY(EditDefaultsOnly, Category = TaggedObject, meta = (DisplayName = "Exclusion Tags"))
	FVerseTagTypeInfoContainer ExclusionTags;
};

namespace TagQueryUtils
{
	// FORT-687867: This should not exist, it has to be removed. We should never try to get an actor from the execution context.
	// When this is removed we can remove the Owner from the ContentScope
	// Utility function which tries to obtain an AActor from the active execution context content scope.
	VERSETAGS_API const AActor* GetActorFromActiveVerseExecutionContentScope();
}

// The Tag Query World Subsystem keeps track of tagged objects spawned in the world.
UCLASS(MinimalAPI, Abstract)
class UTaggedObjectQueryWorldSubsystemBase : public UWorldSubsystem
{
	GENERATED_BODY()

public:

	static UE_API UTaggedObjectQueryWorldSubsystemBase* GetFromWorld(const UWorld* World);

	// Called on PostInitializeComponent to add an object to TaggedObjects map
	// The object must support the VerseTagAssetInterface
	virtual void RegisterObjectWithTags(UObject* TaggedObject) {};

	// Called on Remove to remove an object from TaggedObjects map
	// The object must support the VerseTagAssetInterface
	virtual void UnregisterObjectWithTags(UObject* TaggedObject) PURE_VIRTUAL(UTaggedObjectQueryWorldSubsystemBase::UnregisterObjectWithTags, );

	// Return the first object that has a specific tag. No other logic, like exclusion rules is run. Use FindObjectsWithTags if more complex logic is needed.
	virtual UObject* FindObjectWithTag(const FVerseTagTypeInfo& RequiredTag, const AActor* QueryingActor) PURE_VIRTUAL(UTaggedObjectQueryWorldSubsystemBase::FindObjectWithTag, return nullptr;);

	// Return objects that have a specific tag. No other logic, like exclusion rules is run. Use FindObjectsWithTags if more complex logic is needed.
	virtual void FindObjectsWithTag(const FVerseTagTypeInfo& RequiredTag, const AActor* QueryingActor, TArray<UObject*>& OutObjects) PURE_VIRTUAL(UTaggedObjectQueryWorldSubsystemBase::FindObjectsWithTag, );

	// Return objects that match the set of tag requirements specified
	virtual int FindObjectsWithTags(const FTaggedObjectFinderEntry& TagRequirements, const AActor* QueryingActor, TArray<UObject*>& OutObjects, bool bSortFoundObjects = false) PURE_VIRTUAL(UTaggedObjectQueryWorldSubsystemBase::FindObjectsWithTags, return 0;);
};

#undef UE_API
