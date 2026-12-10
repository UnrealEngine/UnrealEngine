// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "EngineDefines.h"
#include "GameFramework/Actor.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Relevancy/TakeRecorderRelevancyRuleSet.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#endif // UE_ENABLE_DEBUG_DRAWING

#include "TakeRecorderRelevancyRuleSetActor.generated.h"

#define UE_API TAKESCORE_API

class APlayerController;
class FObjectInitializer;
class FObjectPreSaveContext;
class UCanvas;
class UTakeRecorderRelevancyEvaluator;
class UTakeRecorderRelevancyRuleSetTemplate;
struct FPropertyChangedEvent;

/** What a rule set actor last brought one of its evaluators in line with. */
USTRUCT(meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyRuleSetActorSyncState
{
	GENERATED_BODY()

	/** Id of the template entry the evaluator was created from. */
	UPROPERTY()
	FGuid EntryId;

	/** Template settings the evaluator was last brought in line with. A setting that differs from these was changed on the actor. */
	UPROPERTY()
	FInstancedPropertyBag Settings;
};

/**
 * The evaluators of a rule set actor and their sync state, kept in step with each other internally so the actor does not have
 * to manage the two in lockstep itself.
 */
USTRUCT(meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyRuleSetActorEvaluators
{
	GENERATED_BODY()

	/** @return The evaluators. Null entries are evaluators whose class could not be loaded. */
	TConstArrayView<TObjectPtr<UTakeRecorderRelevancyEvaluator>> GetEvaluators() const
	{
		return Evaluators;
	}

	/** Discards the evaluators and their sync state. */
	void Reset()
	{
		Evaluators.Reset();
		SyncStates.Reset();
	}

	/**
	 * Brings the evaluators in line with the template entries. Each evaluator is matched to the entry it was created from, so it
	 * follows that entry when entries are added, removed or reordered, and keeps settings changed on the actor.
	 *
	 * @param InTemplate	Template to sync the evaluators with.
	 * @param InOuter	Outer for any evaluator that must be created.
	 * @param bInMarkDirty	True to record changed evaluators for undo and saving.
	 * @return True if the evaluators or their settings changed.
	 */
	UE_API bool SyncWithTemplate(const UTakeRecorderRelevancyRuleSetTemplate& InTemplate, UObject* InOuter, bool bInMarkDirty);

private:
	/**
	 * Evaluators that must all accept an object for it to be relevant. One per template entry, in the same order. An evaluator
	 * whose class is changed here is replaced from its template entry, losing its settings, the next time the actor is brought in
	 * line with its template, such as when the template changes or the level is next loaded.
	 */
	UPROPERTY(EditInstanceOnly, Instanced, EditFixedSize, NoClear, Category = "Relevancy", meta = (AllowPrivateAccess = "true", ShowInnerProperties))
	TArray<TObjectPtr<UTakeRecorderRelevancyEvaluator>> Evaluators;

	/** One per evaluator, in the same order: the template entry it was created from and the settings it was last brought in line with. */
	UPROPERTY()
	TArray<FTakeRecorderRelevancyRuleSetActorSyncState> SyncStates;
};

/**
 * A rule set placed in a level, which any number of relevant sources can use. It owns its evaluators, created from its
 * template, so every source using it shares them. Settings changed on the actor apply to takes in progress.
 */
UCLASS(MinimalAPI, Experimental, NotBlueprintable, HideCategories = (Rendering, Physics, Collision, Input, HLOD, Cooking, LOD, Networking, Replication, DataLayers, WorldPartition))
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ATakeRecorderRelevancyRuleSetActor : public AActor
{
	GENERATED_BODY()

public:
	/** Creates the root component, and the editor sprite in editor builds. */
	UE_API explicit ATakeRecorderRelevancyRuleSetActor(const FObjectInitializer& InObjectInitializer);

	//~ Begin AActor
	UE_API virtual void PostRegisterAllComponents() override;
	UE_API virtual void PostUnregisterAllComponents() override;
#if WITH_EDITOR
	UE_API virtual void PreSave(FObjectPreSaveContext InObjectSaveContext) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif // WITH_EDITOR
	//~ End AActor

	/**
	 * Replaces the template and creates new evaluators from it, discarding any settings changed on this actor. Records the change
	 * for undo and saving. To spawn an actor at runtime, call this between SpawnActorDeferred and FinishSpawning.
	 *
	 * @param InTemplate	Template to create the evaluators from.
	 */
	UE_API void BuildFromTemplate(UTakeRecorderRelevancyRuleSetTemplate& InTemplate);

	/**
	 * Brings the evaluators in line with the template. Settings changed on this actor are kept, and follow their template entry when
	 * entries are reordered. Evaluators added to or removed from the template are added or removed here, and apply to takes from the
	 * next one.
	 *
	 * @param bInMarkDirty	True to record the change for undo and saving.
	 */
	UE_API void SyncWithTemplate(bool bInMarkDirty);

	/** @return The template the evaluators were created from. */
	const TSoftObjectPtr<UTakeRecorderRelevancyRuleSetTemplate>& GetTemplate() const
	{
		return Template;
	}

	/** @return The evaluators. Null entries are evaluators whose class could not be loaded. */
	TConstArrayView<TObjectPtr<UTakeRecorderRelevancyEvaluator>> GetEvaluators() const
	{
		return Evaluators.GetEvaluators();
	}

	/** @return The evaluators in the form a monitor takes. They are shared, not copied. */
	UE_API FTakeRecorderRelevancyRuleSet ToRuleSet() const;

	/** @return A number that changes whenever the evaluators or their settings change, so users of the actor can tell they are out of date. */
	int32 GetRevision() const
	{
		return Revision;
	}

private:
#if UE_ENABLE_DEBUG_DRAWING
	/** Draws the evaluators in viewports showing this actor's world. */
	void OnDebugDraw(UCanvas* InCanvas, APlayerController* InPlayerController);

	/** Handle of the debug draw registration. */
	FDebugDrawerHandle DebugDrawHandle;
#endif // UE_ENABLE_DEBUG_DRAWING

	/** Template the evaluators are created from. Changing it creates new evaluators, discarding any settings changed on this actor. */
	UPROPERTY(EditInstanceOnly, Category = "Relevancy", meta = (AllowPrivateAccess = "true"))
	TSoftObjectPtr<UTakeRecorderRelevancyRuleSetTemplate> Template;

	/** The evaluators and their sync state. See FTakeRecorderRelevancyRuleSetActorEvaluators. */
	UPROPERTY(EditInstanceOnly, Category = "Relevancy", meta = (AllowPrivateAccess = "true", ShowOnlyInnerProperties))
	FTakeRecorderRelevancyRuleSetActorEvaluators Evaluators;

	/** See GetRevision. */
	int32 Revision = 0;

#if WITH_EDITORONLY_DATA
	/** True once the evaluators were brought in line with the template after the actor's components were first registered. */
	bool bSyncedAfterRegister = false;
#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
