// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/ITakeRecorderRelevancyMonitor.h"
#include "TakeRecorderRelevantActorEmptyIncludeBehavior.h"
#include "TakeRecorderRelevantSource.h"
#include "TakeRecorderSource.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "TakeRecorderRelevantActorSource.generated.h"

class AActor;
class ULevelSequence;
class UObject;
class UTakeRecorderSources;
class UWorld;

#define UE_API TAKERECORDERSOURCES_API

/**
 * A recording source that records world actors as they become relevant during a take. An actor is relevant when its class
 * is permitted and at least one rule set accepts it. A rule set accepts an actor when every evaluator in it does. Each
 * relevant actor is recorded by its own actor source from the frame it becomes relevant until the end of the take.
 */
UCLASS(MinimalAPI, Category="Actors", Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderRelevantActorSource : public UTakeRecorderRelevantSource
{
	GENERATED_BODY()

public:
	UE_API UTakeRecorderRelevantActorSource(const FObjectInitializer& ObjInit);

	/** Adds InClass to the set of actor classes to include. Adding a class already in the set does nothing. Previewed immediately. */
	void AddIncludeActorClass(TSubclassOf<AActor> InClass)
	{
		IncludeActorClasses.Add(InClass);
		MarkPreviewOutOfDate();
	}

	/** Removes InClass from the set of actor classes to include. Does nothing if the class is not already included. Previewed immediately. */
	void RemoveIncludeActorClass(TSubclassOf<AActor> InClass)
	{
		IncludeActorClasses.Remove(InClass);
		MarkPreviewOutOfDate();
	}

	/** Adds InClass to the set of actor classes to exclude. Adding a class already in the set does nothing. Previewed immediately. */
	void AddExcludeActorClass(TSubclassOf<AActor> InClass)
	{
		ExcludeActorClasses.Add(InClass);
		MarkPreviewOutOfDate();
	}

	/** Removes InClass from the set of actor classes to exclude. Does nothing if the class is not already excluded. Previewed immediately. */
	void RemoveExcludeActorClass(TSubclassOf<AActor> InClass)
	{
		ExcludeActorClasses.Remove(InClass);
		MarkPreviewOutOfDate();
	}

	/** Clears the set of actor classes to include, so EmptyIncludeBehavior decides which classes are considered. Previewed immediately. */
	void ResetIncludeActorClasses()
	{
		IncludeActorClasses.Reset();
		MarkPreviewOutOfDate();
	}

	/** Clears the set of actor classes to exclude. Previewed immediately. */
	void ResetExcludeActorClasses()
	{
		ExcludeActorClasses.Reset();
		MarkPreviewOutOfDate();
	}

	/** Sets what happens when no actor class is included. Applies from the next take; previewed immediately. */
	void SetEmptyIncludeBehavior(ETakeRecorderRelevantActorEmptyIncludeBehavior InEmptyIncludeBehavior)
	{
		EmptyIncludeBehavior = InEmptyIncludeBehavior;
		MarkPreviewOutOfDate();
	}

	/** Sets whether spawned actors, existing actors or both are considered. Applies from the next take; previewed immediately. */
	void SetCandidateFlags(ETakeRecorderRelevancyCandidateFlags InCandidateFlags)
	{
		CandidateFlags = static_cast<uint8>(InCandidateFlags);
		MarkPreviewOutOfDate();
	}

	//~ Begin UTakeRecorderRelevantSource
	UE_API virtual void GetRelevancyCandidateClasses(TArray<const UClass*>& OutClasses) const override;
	UE_API virtual FName GetPreviewShowFlagName() const override;
	UE_API virtual TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor> MakePreviewMonitor(UWorld& InWorld) override;
	//~ End UTakeRecorderRelevantSource

protected:

	//~ Begin UTakeRecorderSource
	UE_API virtual void Initialize() override;
	UE_API virtual TArray<UTakeRecorderSource*> PreRecording(ULevelSequence* InSequence, FMovieSceneSequenceID InSequenceID, ULevelSequence* InRootSequence, FManifestSerializer* InManifestSerializer) override;
	UE_API virtual TArray<UTakeRecorderSource*> PostRecording(ULevelSequence* InSequence, ULevelSequence* InRootSequence, const bool bCancelled) override;
	UE_API virtual FText GetDisplayTextImpl() const override;
	UE_API virtual FText GetDescriptionTextImpl() const override;
	UE_API virtual FText GetWarningTextImpl() const override;
	UE_API virtual FText GetAddSourceDisplayTextImpl() const override;
	// This source does not support subscenes, but each of the recorded actors would be placed in subscenes if the option is enabled
	virtual bool SupportsSubscenes() const override
	{
		return false;
	}
	//~ End UTakeRecorderSource

	//~ Begin UTakeRecorderRelevantSource
	UE_API virtual const UTakeRecorderRelevantSourceDefaults* GetSourceDefaults() const override;
	UE_API virtual TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor> MakeMonitor() override;
	//~ End UTakeRecorderRelevantSource

	/** Only actors of these classes or their subclasses are considered. When empty, EmptyIncludeBehavior decides which classes are considered. */
	UPROPERTY(EditAnywhere, Category = "Relevancy", meta = (AllowAbstract = "true"))
	TSet<TSubclassOf<AActor>> IncludeActorClasses;

	/** What happens when IncludeActorClasses is empty: no actor is considered, or every actor that is not excluded is. Applies from the next take. */
	UPROPERTY(EditAnywhere, Category = "Relevancy")
	ETakeRecorderRelevantActorEmptyIncludeBehavior EmptyIncludeBehavior = ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordNothing;

	/** Actors of these classes or their subclasses are never considered, even if they match an included class. */
	UPROPERTY(EditAnywhere, Category = "Relevancy", meta = (AllowAbstract = "true"))
	TSet<TSubclassOf<AActor>> ExcludeActorClasses;

	/**
	 * Whether actors spawned during the take, actors that exist when it starts or are streamed in, or both are considered.
	 * With neither, no actor is recorded. Applies from the next take.
	 */
	UPROPERTY(EditAnywhere, Category = "Relevancy", meta = (Bitmask, BitmaskEnum = "/Script/TakesCore.ETakeRecorderRelevancyCandidateFlags"))
	uint8 CandidateFlags = static_cast<uint8>(ETakeRecorderRelevancyCandidateFlags::Spawned | ETakeRecorderRelevancyCandidateFlags::Existing);

private:
	/** Find and gather any warnings that should be flagged to the user. */
	TArray<FText> FindAndGatherWarnings() const;

	/** Check if the class filter and candidate flags of this source overlaps or matches that of another relevant actor source in the parent sources. */
	bool OverlapsClassAndFlagsWithOtherSource() const;

	/**
	 * Starts or resumes recording an actor that becomes relevant, and suspends recording an actor that becomes irrelevant.
	 * Only actor sources created by this source are suspended or resumed. An actor already recorded by another source is
	 * left to that source.
	 */
	void HandleRelevancyChanged(FObjectKey InCandidateKey, UObject* InCandidate, UE::TakesCore::ITakeRecorderRelevancyMonitor::ERelevancyChangeType InChangeType);

	/** @return True if InActor, or its editor or PIE counterpart, is the target of any actor source in the owning sources. */
	bool IsActorAlreadyRecorded(AActor* InActor);

	/** Adds InActor and its editor and PIE counterparts to RecordedActors after this source has created an actor source for it. */
	void MarkActorRecorded(AActor* InActor);

	/** Rebuilds RecordedActors from the owning sources. */
	void RebuildRecordedActors();

	/** Sequence being recorded into, used to start actor sources mid-take. */
	TWeakObjectPtr<ULevelSequence> TargetLevelSequence;

	/** The sources list that owns this source. */
	TWeakObjectPtr<UTakeRecorderSources> OwningSources;

	/** Targets of every actor source in OwningSources, and their editor and PIE counterparts. */
	TSet<FObjectKey> RecordedActors;

	/** Sources serial number of OwningSources when RecordedActors was last brought up to date. */
	uint32 CachedSourcesSerial = 0;
};

#undef UE_API
