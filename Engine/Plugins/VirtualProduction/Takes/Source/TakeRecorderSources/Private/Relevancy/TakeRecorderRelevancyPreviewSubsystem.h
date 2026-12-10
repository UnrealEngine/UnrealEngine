// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "Stats/Stats.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "TakeRecorderRelevancyPreviewSubsystem.generated.h"

class APlayerController;
class UCanvas;
class UTakeRecorderRelevantSource;
class UTakeRecorderSubsystem;

namespace UE::TakesCore
{
class ITakeRecorderRelevancyMonitor;
} // namespace UE::TakesCore

/**
 * Previews relevancy outside a take while a relevancy show flag is on in a viewport of this world. Relevant sources in the Take
 * Recorder panel preview their own candidates. Without a relevant actor source, every actor is previewed against every rule set
 * actor in the world. Paused while recording. Updated at the rate set by TakeRecorder.Relevancy.PreviewUpdateRate.
 */
UCLASS(Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderRelevancyPreviewSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Defined out of line, as Previews holds unique pointers to the forward-declared monitor interface. */
	virtual ~UTakeRecorderRelevancyPreviewSubsystem() override;

	//~ Begin USubsystem
	virtual bool ShouldCreateSubsystem(UObject* InOuter) const override;
	virtual void Initialize(FSubsystemCollectionBase& InCollection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	//~ Begin FTickableGameObject
	virtual void Tick(float InDeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override
	{
		return true;
	}
	//~ End FTickableGameObject

private:
	/** Starts watching InShowFlagName, so a preview starts once it is on. Does nothing if it is already watched or is not a registered show flag. */
	void WatchShowFlag(FName InShowFlagName);

	/** Starts watching the preview show flag of every relevant source in the Take Recorder panel. */
	void WatchSourceShowFlags(const UTakeRecorderSubsystem& InTakeRecorderSubsystem);

	/** Records that InShowFlagName is on in a viewport of this world. */
	void HandleShowFlagDraw(UCanvas* InCanvas, APlayerController* InPlayerController, FName InShowFlagName);

	/** Draws the evaluators of the previewed sources' own rule sets. Rule set actors draw their own. */
	void HandleEvaluatorsDraw(UCanvas* InCanvas, APlayerController* InPlayerController);

	/** @return True if InCanvas is drawing a view of this world. */
	bool IsDrawingThisWorld(const UCanvas* InCanvas) const;

	/** @return True if InShowFlagName was on in a viewport of this world recently. */
	bool IsShowFlagActive(FName InShowFlagName, double InNow) const;

	/** @return A value that changes whenever the previews must be rebuilt. */
	uint32 ComputeSignature(TConstArrayView<UTakeRecorderRelevantSource*> InSources, double InNow) const;

	/** Replaces the previews with ones for the active show flags. */
	void RebuildPreviews(TConstArrayView<UTakeRecorderRelevantSource*> InSources, double InNow);

	/** Stops every preview. */
	void ReleasePreviews();

	/**
	 * Tries to get a pointer to the Take Recorder Subsystem.
	 * If WeakTakeRecorderSubsystem is valid, returns the underlying pointer.
	 * Otherwise queries the GEngine and stores the return value in WeakTakeRecorderSubsystem before returning the value.
	 *
	 * @return Pointer to the Take Recorder Subsystem. Can be null.
	 */
	UTakeRecorderSubsystem* TryGetTakeRecorderSubsystem();

#if WITH_EDITOR
	/** Rebuilds the previews at the next update if an evaluator was replaced, such as when a Blueprint evaluator is recompiled. */
	void HandleObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap);

	/** Handle of the object replacement binding. */
	FDelegateHandle ObjectsReplacedHandle;
#endif // WITH_EDITOR

	/** Debug draw registration per watched show flag. */
	TMap<FName, FDebugDrawerHandle> ShowFlagHandles;

	/** Debug draw registration for the evaluators show flag. */
	FDebugDrawerHandle EvaluatorsDrawHandle;

	/** Time each watched show flag was last seen on in a viewport of this world. */
	TMap<FName, double> LastShowFlagActivity;

	/** Running previews. Each monitor draws its own relevant candidates under its own show flag. */
	TArray<TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor>> Previews;

	/** Weak pointer to the Take Recorder Subsystem, to avoid fetching every tick. */
	TWeakObjectPtr<UTakeRecorderSubsystem> WeakTakeRecorderSubsystem;

	/** Signature of the configuration the previews were built from. Only meaningful while bHasPreviewSignature is true. */
	uint32 PreviewSignature = 0;

	/** Whether PreviewSignature describes the running previews. False forces a rebuild at the next update. */
	bool bHasPreviewSignature = false;

	/** Seconds until the next update. */
	double TimeUntilUpdate = 0.0;
};
