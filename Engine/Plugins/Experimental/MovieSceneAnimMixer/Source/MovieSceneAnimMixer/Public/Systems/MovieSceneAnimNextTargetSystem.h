// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimMixerComponentTypes.h"
#include "CoreTypes.h"
#include "EntitySystem/MovieSceneEntitySystem.h"
#include "HAL/ThreadSafeBool.h"
#include "MovieSceneAnimMixerModule.h"
#include "MovieSceneMixedAnimationTarget.h"
#include "Injection/IEvaluationModifier.h"
#include "Injection/InjectionRequest.h"
#include "Component/AnimNextComponent.h"
#include "MovieSceneAnimNextTargetSystem.generated.h"

class UUAFSystem;


struct FAnimNextEvaluationTask;

struct FMovieSceneAnimMixerEvaluationModifier : public UE::UAF::IEvaluationModifier
{
	FMovieSceneAnimMixerEvaluationModifier(TSharedPtr<FAnimNextEvaluationTask> InTaskToInject)
		: TaskToInject(InTaskToInject)
	{
	}

	// IEvaluationModifier interface
	virtual void PreEvaluate(UE::UAF::FEvaluateTraversalContext& Context) const override {}

	virtual void PostEvaluate(UE::UAF::FEvaluateTraversalContext& Context) const override;

	TSharedPtr<FAnimNextEvaluationTask> TaskToInject = nullptr;

};

/**
 * Declaring a unique target for targeting an injection site on an Unreal Animation Framework module. Will find the default injection site, or one specified by name.
 */
USTRUCT(meta=(DisplayName="UAF Module Injection"))
struct MOVIESCENEANIMMIXER_API FMovieSceneAnimNextInjectionTarget : public FMovieSceneMixedAnimationTarget
{
	GENERATED_BODY()

	FMovieSceneAnimNextInjectionTarget(const FAnimNextSoftVariableReference& InVariableReference)
		: InjectionSite(InVariableReference)
	{

	}

	FMovieSceneAnimNextInjectionTarget()
		: InjectionSite()
	{

	}


	UPROPERTY()
	FName InjectionSiteName_DEPRECATED;

	// Site to use for injection. If empty will use the default one found for the actor.
	UPROPERTY(EditAnywhere, Category="Animation", meta = (AllowedType = "FAnimNextAnimGraph"))
	FAnimNextVariableReference InjectionSite;


	inline friend uint32 GetTypeHash(const FMovieSceneAnimNextInjectionTarget& Target)
	{
		return HashCombine(GetTypeHash(FMovieSceneAnimNextInjectionTarget::StaticStruct()), GetTypeHash(Target.InjectionSite));
	}

#if WITH_EDITORONLY_DATA
	bool Serialize(FArchive& Ar);
	void PostSerialize(const FArchive& Ar);
#endif

#if WITH_EDITOR
	virtual FText GetShortDisplayName() const override
	{
		if (!InjectionSite.IsNone())
		{
			return FText::FromName(InjectionSite.GetName());
		}
		return NSLOCTEXT("MovieSceneAnimNextInjectionTarget", "UAFModuleInjection", "UAF Module Injection");
	}
#endif
};

struct FMovieSceneAnimNextTargetData
{
	TWeakObjectPtr<UUAFComponent> AnimNextComponent = nullptr;
	UE::UAF::FInjectionSite InjectionSite;
	UE::UAF::FInjectionRequestPtr InjectionRequestHandle = nullptr;
	TSharedPtr<FMovieSceneAnimMixerEvaluationModifier> Modifier = nullptr;

	/** The authored site a node tree was last published to, so it can be cleared when the target goes. */
	FAnimNextVariableReference PublishedSite;

	/** Whether anything was published, since an unset tag is a valid site rather than an absence. */
	bool bHasPublishedTree = false;

	/**
	 * Whether a site node in this actor's graph has reported itself, which is what says the actor
	 * takes a node tree rather than a program.
	 *
	 * Written from inside the module's update, where the component holding the report is reachable,
	 * and read on the game thread. Shared so it outlives the queued task that writes it.
	 */
	TSharedPtr<FThreadSafeBool> bSiteNodeReported;

	/** Which form this target consumes, re-resolved each evaluation. */
	UE::MovieScene::EAnimMixerBackend ResolvedBackend = UE::MovieScene::EAnimMixerBackend::Tasks;
};

// System that handles applying animation mixer evaluation tasks to an injection site in an Unreal Animation Framework module
UCLASS(MinimalAPI)
class UMovieSceneAnimNextTargetSystem
	: public UMovieSceneEntitySystem
{
public:

	GENERATED_BODY()

	UMovieSceneAnimNextTargetSystem(const FObjectInitializer& ObjInit);

	MOVIESCENEANIMMIXER_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	void OnUnlink() override;

	TArray<FMovieSceneAnimNextTargetData> CurrentTargets;

	/**
	 * Which form a target consumes, from the actor it drives rather than from a setting.
	 *
	 * An actor whose graph declares a mixer injection site can only take a node tree, and one
	 * authored for the old injection can only take a program, so the two kinds work side by side.
	 * With Sequencer.AnimMixer.UseAnimOps off no node tree is produced, so every target takes a program.
	 */
	UE::MovieScene::EAnimMixerBackend ResolveBackend(const FMovieSceneAnimNextTargetData& TargetData);

private:

	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;

	/**
	 * Module assets a site node has reported from.
	 *
	 * A report only becomes readable the update after the graph runs, so the first actor using a
	 * given module resolves to a program for one evaluation. Remembering the asset means every
	 * later actor sharing it resolves correctly straight away.
	 *
	 * The weak pointer is what tells a remembered asset from a new one allocated at its address
	 * after it was collected.
	 */
	TMap<FObjectKey, TWeakObjectPtr<const UUAFSystem>> NodeAuthoredModules;
};