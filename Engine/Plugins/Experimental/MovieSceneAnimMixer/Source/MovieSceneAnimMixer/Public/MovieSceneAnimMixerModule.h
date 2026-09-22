// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IAnimGraphRuntime_SequencerMixerTargetConnector.h"
#include "Modules/ModuleInterface.h"
#include "HAL/IConsoleManager.h"

MOVIESCENEANIMMIXER_API DECLARE_LOG_CATEGORY_EXTERN(LogMovieSceneAnimMixer, Log, All);

struct FAnimationUpdateContext;

namespace UE::UAF
{
	struct FEvaluationVM;
}

DECLARE_MULTICAST_DELEGATE_TwoParams(FPreEvaluateMixerTasks, const FAnimationUpdateContext&, UE::UAF::FEvaluationVM&);

namespace UE::MovieScene
{
	extern MOVIESCENEANIMMIXER_API FName GSequencerDefaultAnimNextInjectionSite;
	
	extern MOVIESCENEANIMMIXER_API FAutoConsoleVariableRef CVarDefaultAnimNextInjectionSite;

	/**
	 * Which form of the mixer's result a target consumes.
	 *
	 * Both are produced from one pass of the same policy, so this selects a backend rather than a
	 * behaviour. A target must consume exactly one of them, or two writers reach the same pose.
	 */
	enum class EAnimMixerBackend : uint8
	{
		/** An FAnimNextEvaluationTask program, run by whoever consumes it. */
		Tasks,

		/** A tree of UAF anim nodes and anim ops. */
		Nodes,
	};

	/**
	 * Whether the mixer produces a node tree at all.
	 *
	 * Off, every target consumes a program and nothing changes. On, every target consumes a tree
	 * except a UAF actor set up for the old injection, which has no way to read one and so keeps its
	 * program. Publishing a tree no target reads is harmless, so the mixer produces one whenever this
	 * is on and leaves choosing between the two forms to the target.
	 */
	MOVIESCENEANIMMIXER_API bool ShouldUseAnimOpMixer();

	/** What is known about the graph a UAF injection target drives, which is what decides its backend. */
	struct FAnimMixerBackendFacts
	{
		/** Whether a UAF module was reachable at all. Without one there is nothing to drive either way. */
		bool bHasModule = false;

		/** Whether a site node in this actor's graph has reported itself. */
		bool bSiteReported = false;

		/** Whether a site node has reported from this module before, on this or another actor. */
		bool bModuleIsNodeAuthored = false;
	};

	/**
	 * Which form a UAF injection target consumes.
	 *
	 * Separated from gathering the facts so the choice is a table rather than something spread through
	 * a per-entity pass.
	 */
	MOVIESCENEANIMMIXER_API EAnimMixerBackend ResolveAnimMixerBackend(
		bool bUseAnimOps,
		const FAnimMixerBackendFacts& Facts);

class FMovieSceneAnimMixerModule : public IModuleInterface, public IAnimGraphRuntime_SequencerMixerTargetConnector
{
	// IModuleInterface interface
	MOVIESCENEANIMMIXER_API virtual void StartupModule() override;
	MOVIESCENEANIMMIXER_API virtual void ShutdownModule() override;
	
	virtual void ApplySequencerMixedPose(FPoseContext& Output, FName InTargetName) const override;

};

}
