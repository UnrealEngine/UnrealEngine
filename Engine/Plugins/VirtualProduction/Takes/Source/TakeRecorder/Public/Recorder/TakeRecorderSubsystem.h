// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/EngineSubsystem.h"
#include "TakeRecorder.h"
#include "TakeRecorderSources.h"
#include "Tickable.h"

#include "TakeRecorderSubsystem.generated.h"

struct FNamingTokensEvaluationData;
class ULevelSequence;
class UTakeRecorderNamingTokensData;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTakeRecorderPreInitialize);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTakeRecorderInitialized);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTakeRecorderStarted);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTakeRecorderStopped);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FTakeRecorderFinished, ULevelSequence*, SequenceAsset);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTakeRecorderCancelled);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FTakeRecorderMarkedFrameAdded, const FMovieSceneMarkedFrame&, MarkedFrame);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FTakeRecorderSlateChanged, const FString&, Slate, UTakeMetaData*, TakeMetaData);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FTakeRecorderTakeNumberChanged, int32, TakeNumber, UTakeMetaData*, TakeMetaData);

/**
 * Dynamic delegates for source modification. These are reproductions of static ones declared under UTakeRecorderSource.
 * We do this so we can successfully leverage static delegates within the TakesCore module, firing when any change is made for
 * any source owner. We define new ones here so they can be blueprint assignable.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTakeRecorderSourceAddedDynamic, UTakeRecorderSource*, Source);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTakeRecorderSourceRemovedDynamic, UTakeRecorderSource*, Source);

/**
* UTakeRecorderSubsystem Subsystem for Take Recorder.
* SetTargetSequence() needs to be called at least once prior to use. This will perform additional initialization
* and register the subsystem as tickable currently required to cache level metadata.
*/
UCLASS()
class TAKERECORDER_API UTakeRecorderSubsystem : public UEngineSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// Begin FTickableGameObject
	virtual ETickableTickType GetTickableTickType() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override;
	virtual bool IsTickable() const override;
	virtual bool IsTickableWhenPaused() const override;
	virtual bool IsTickableInEditor() const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	// ~End FTickableGameObject
	
	/**
	 * Provide sequence data for this take recorder. This will also perform initialization of the subsystem.
	 * This must be called prior to any usage.
	 *
	 * @param InData The sequence parameters, which are mutually exclusive. They can all be null.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder, meta=(AutoCreateRefTerm="InData"))
	void SetTargetSequence(const FTakeRecorderSequenceParameters& InData = FTakeRecorderSequenceParameters());
	
	/** Set the record into level sequence. */
	void SetRecordIntoLevelSequence(ULevelSequence* LevelSequence);

	/** Can we review the last recording? */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool CanReviewLastRecording() const;
	
	/**
	 * Supply the last recording if it exists.
	 * @return true if it can be reviewed, false if it there isn't a recording to review.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool ReviewLastRecording();

	/**
	 * Begin a new recording.
	 * @param bOpenSequencer If sequencer should open when starting the recording.
	 * @param bShowErrorMessage If an error message should be displayed on failure.
	 * @return true if the recording was started successfully.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool StartRecording(bool bOpenSequencer = true, bool bShowErrorMessage = true);

	/**
	 * Stop an existing recording.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void StopRecording();

	/**
	 * Cancel an in-progress recording.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void CancelRecording(bool bShowConfirmMessage = true);

	/**
	 * Reset to the pending take.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void ResetToPendingTake();

	/**
	 * Clear the pending take.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void ClearPendingTake();

	/** Retrieve the pending take. This may be null. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	UTakePreset* GetPendingTake() const;

	/** Revert any changes restoring the preset origin. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void RevertChanges();
	
	// ~Begin Sources
	/** Add a source by a source class. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder, meta = (DeterminesOutputType = "InSourceClass"))
	UTakeRecorderSource* AddSource(const TSubclassOf<UTakeRecorderSource> InSourceClass);
	
	/** Remove a given source. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void RemoveSource(UTakeRecorderSource* InSource);

	/** Remove all sources from the current sequence. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void ClearSources();

	/** Retrieve the sources. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	UTakeRecorderSources* GetSources() const;
	
	/** Retrieve all sources for the current sequence. */
	TArrayView<UTakeRecorderSource* const> GetAllSources() const;

	/**
	 * Retrieves a copy of the list of sources that are being recorded. This is intended for Blueprint usages which cannot
	 * use TArrayView.
	 * DO NOT MODIFY THIS ARRAY, modifications will be lost.
	 */
	UFUNCTION(BlueprintPure, DisplayName = "Get Sources (Copy)", Category = TakeRecorder)
	TArray<UTakeRecorderSource*> GetAllSourcesCopy() const;

	/** Retrieve the first source of the given class. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder, meta = (DeterminesOutputType = "InSourceClass"))
	UTakeRecorderSource* GetSourceByClass(const TSubclassOf<UTakeRecorderSource> InSourceClass) const;

	/*
	 * Add an actor as a source.
	 * 
	 * @param InActor The actor that should be added to Sources. Note that this can include ALevelSequenceActors.
	 * @param bReduceKeys Enable/disable key reduction on all the sources registered
	 * @param bShowProgress Enable/disable the dialog box showing progress for the potentially slow parts of finalizing the take
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void AddSourceForActor(AActor* InActor, bool bReduceKeys = true, bool bShowProgress = true);

	/**
	 * Remove an actor from available sources.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void RemoveActorFromSources(AActor* InActor);

	/** Retrieve the actor from a source, if applicable. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	AActor* GetSourceActor(UTakeRecorderSource* InSource) const;
	// ~End Sources
	
	/** Retrieve the current take recorder state. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	ETakeRecorderState GetState() const;

	/**
	 * Directly set the take number.
	 * @param InNewTakeNumber The new take number to set.
	 * @param bEmitChanged Whether to broadcast events signaling the take number has changed.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void SetTakeNumber(int32 InNewTakeNumber, bool bEmitChanged = true);

	/** Compute the next take number given a slate. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	int32 GetNextTakeNumber(const FString& InSlate) const;

	/** Find both the current maximum take value and the total number of takes for a given slate. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void GetNumberOfTakes(const FString& InSlate, int32& OutMaxTake, int32& OutNumTakes) const;

	/**
	 * Retrieve all slates.
	 * @param InPackagePath [Optional] Scope the search to a specific folder, recursively.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	TArray<FAssetData> GetSlates(FName InPackagePath = NAME_None) const;
	
	/**
	 * Directly set the slate name.
	 * @param InSlateName The new slate name to set.
	 * @param bEmitChanged Whether to broadcast events signaling the slate name has changed.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void SetSlateName(const FString& InSlateName, bool bEmitChanged = true);

	/** Mark the current frame. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool MarkFrame();

	/**
	 * Access the frame rate for this take
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	FFrameRate GetFrameRate() const;
	
	/**
	 * Set the frame rate for this take
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void SetFrameRate(FFrameRate InFrameRate);
	
	/**
	 * Set if the frame rate is set from the Timecode frame rate
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void SetFrameRateFromTimecode();

	/** Import a preset to the transient preset. */
	void ImportPreset(const FAssetData& InPreset);

	/** If Take Recorder is currently reviewing. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool IsReviewing() const;

	/** If Take Recorder is currently recording. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool IsRecording() const;

	/**
	 * Retrieve the current sequence's countdown.
	 * @param OutValue The current value of the countdown.
	 * @return True if we are in a countdown sequence, false otherwise.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	bool TryGetSequenceCountdown(float& OutValue) const;

	/**
	 * Sets the current sequence's countdown.
	 * @param InSeconds Time in seconds.
	 */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void SetSequenceCountdown(float InSeconds);

	/** Retrieve additional settings objects from a source. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	TArray<UObject*> GetSourceRecordSettings(UTakeRecorderSource* InSource) const;

	/** Retrieve the global take recorder settings. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	FTakeRecorderParameters GetGlobalRecordSettings() const;

	/** Set the global take recorder settings. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	void SetGlobalRecordSettings(const FTakeRecorderParameters& InParameters);
	
	/** Retrieve the current meta data. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	UTakeMetaData* GetTakeMetaData() const;

	/** Return the level sequence we are using. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	ULevelSequence* GetLevelSequence() const;

	/** Retrieve the Supplied Level Sequence if it exists. */
	ULevelSequence* GetSuppliedLevelSequence() const;

	/** Retrieve the Recording Level Sequence if it exists. */
	ULevelSequence* GetRecordingLevelSequence() const;

	/** Retrieve the Record Into Level Sequence if it exists. */
	ULevelSequence* GetRecordIntoLevelSequence() const;

	/** Retrieve the Last Recorded Level Sequence if it exists. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	ULevelSequence* GetLastRecordedLevelSequence() const;

	/** Retrieve the transient preset the subsystem is using. */
	UTakePreset* GetTransientPreset() const;
	
	/** The current take recorder mode. */
	UFUNCTION(BlueprintCallable, Category = TakeRecorder)
	ETakeRecorderMode GetTakeRecorderMode() const;

	/** Retrieve relevant Naming Tokens data for Take Recorder. */
	UTakeRecorderNamingTokensData* GetNamingTokensData() const;

	/** @return Whether there are any pending changes, which ClearPendingTake would discard. */
	bool HasPendingChanges() const;
	
	/**
	 * Retrieve a multi-cast delegate that is triggered when a recording pre-initializes
	 */
	FOnTakeRecordingInitialized& GetOnRecordingPreInitializedEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a recording initializes
	 */
	FOnTakeRecordingInitialized& GetOnRecordingInitializedEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a recording starts
	 */
	FOnTakeRecordingStarted& GetOnRecordingStartedEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a recording is stopped
	 */
	FOnTakeRecordingStopped& GetOnRecordingStoppedEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a recording finishes
	 */
	FOnTakeRecordingFinished& GetOnRecordingFinishedEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a recording is cancelled.
	 */
	FOnTakeRecordingCancelled& GetOnRecordingCancelledEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a source is added.
	 */
	UTakeRecorderSources::FOnSourceAdded& GetOnRecordingSourceAddedEvent();
	/**
	 * Retrieve a multi-cast delegate that is triggered when a source is removed.
	 */
	UTakeRecorderSources::FOnSourceRemoved& GetOnRecordingSourceRemovedEvent();
	
private:
	/**
	 * Allocate the preset required for interacting with this subsystem. Re-uses an existing preset if necessary
	 */
	static UTakePreset* AllocateTransientPreset();

	/** Cache the current available metadata. */
	void CacheMetaData();

	/** Sets the frame rate. */
	void SetFrameRateImpl(const FFrameRate& InFrameRate, bool bFromTimecode);

	/** Calculate and apply the next take number. */
	void IncrementTakeNumber();

	void OnAssetRegistryFilesLoaded();
	void OnRecordingInitialized(UTakeRecorder* Recorder);
	void OnRecordingStarted(UTakeRecorder* Recorder);
	void OnRecordingStopped(UTakeRecorder* Recorder);
	void OnRecordingFinished(UTakeRecorder* Recorder);
	void OnRecordingCancelled(UTakeRecorder* Recorder);
	void OnTakeSlateChanged(const FString& InSlate, UTakeMetaData* InTakeMetaData);
	void OnTakeNumberChanged(int32 InTakeNumber, UTakeMetaData* InTakeMetaData);
	
	/** Update the last level sequence. */
	void SetLastLevelSequence(ULevelSequence *InSequence);

	/** Callback when any source is added. */
	void OnSourceAdded(UTakeRecorderSource* Source);

	/** Callback when any source is removed. */
	void OnSourceRemoved(UTakeRecorderSource* Source);

	/** Setup bindings to our naming tokens. */
	void BindToNamingTokenEvents();
	
	/** Remove bindings to our naming tokens. */
	void UnbindNamingTokensEvents();

	/** Called before our naming tokens class evaluates. Used to populate naming token data with our custom token definitions. */
	void OnTakeRecorderNamingTokensPreEvaluate(const FNamingTokensEvaluationData& InEvaluationData);
	
	/** Handles the UTakePresetSettings::RecordTargetClass changing: Recreates the transient level sequence if recording a transaction. */
	void OnTakePresetSettingsChanged();

	/** Callback when the engine is attempting to force delete objects. */
	void OnPreForceDeleteObjects(const TArray<UObject*>& InObjects);
	
private:
	/** Last data used for initialization. */
	FTakeRecorderSequenceParameters TargetSequenceData;

	/** A transient preset available for the subsystem. */
	UPROPERTY(Transient)
	TObjectPtr<UTakePreset> TransientPreset;

	/** Current supplied level sequence. */
	UPROPERTY()
	TObjectPtr<ULevelSequence> SuppliedLevelSequence;

	/** Current record into level sequence. */
	UPROPERTY()
	TObjectPtr<ULevelSequence> RecordIntoLevelSequence;

	/** Current recording level sequence. */
	UPROPERTY()
	TObjectPtr<ULevelSequence> RecordingLevelSequence;

	/** The last recorded level sequence. */
	UPROPERTY()
	TWeakObjectPtr<ULevelSequence> LastRecordedLevelSequence;

	/** Take meta-data cached from the level sequence if it exists. */
	UPROPERTY()
	TObjectPtr<UTakeMetaData> TakeMetaData;
	
	/** Transient take meta-data owned by this subsystem. Only used if none exists on the level sequence already. */
	UPROPERTY(Transient)
	TObjectPtr<UTakeMetaData> TransientTakeMetaData;

	/** Stored data relevant to our naming tokens. Managed as UObject for transactions. */
	UPROPERTY(Transient)
	TObjectPtr<UTakeRecorderNamingTokensData> NamingTokensData;
	
	// These native delegates are declared elsewhere throughout Take Recorder and we reuse them here. However, it's important
	// the editor subsystem manage its own variants because the order they fire is important for listeners, such as the panel. For example, the
	// editor subsystem may store a strong reference to a sequence which needs to happen before the panel run its logic, otherwise the panel
	// may end up clearing the only strong reference prematurely. Therefor the panel can't directly listen to UTakeRecorder::OnRecordingStartedEvent,
	// but can listen to the editor subsystem's version.
	
	/** Multicast delegate when recording is pre-initialized. For native binding. */
	FOnTakeRecordingPreInitialize OnRecordingPreInitializeEvent;
	/** Multicast delegate when recording is initialized. For native binding. */
	FOnTakeRecordingInitialized ORecordingInitializedEvent;
	/** Multicast delegate for when a recording is started. For native binding. */
	FOnTakeRecordingStarted OnRecordingStartedEvent;
	/** Multicast delegate for when a recording has stopped. For native binding. */
	FOnTakeRecordingStopped OnRecordingStoppedEvent;
	/** Multicast delegate for when a recording has finished. For native binding. */
	FOnTakeRecordingFinished OnRecordingFinishedEvent;
	/** Multicast delegate for when a recording has been cancelled. For native binding. */
	FOnTakeRecordingCancelled OnRecordingCancelledEvent;
	/** Multicast delegate when any source has been added. For native binding. */
	UTakeRecorderSources::FOnSourceAdded OnRecordingSourceAddedEvent;
	/** Multicast delegate when any source has been added. For native binding. */
	UTakeRecorderSources::FOnSourceRemoved OnRecordingSourceRemovedEvent;
	
	FDelegateHandle OnAssetRegistryFilesLoadedHandle;
	FDelegateHandle OnRecordingInitializedHandle, OnRecordingStoppedHandle, OnRecordingFinishedHandle, OnRecordingCancelledHandle;
	FDelegateHandle OnPreForceDeleteObjectsHandle;
	
	/** Whether we should auto apply the next available take number when asset discovery has finished or not */
	bool bAutoApplyTakeNumber;

	/** If SetTargetSequence has been called, and we're fully initialized. */
	bool bHasTargetSequenceBeenSet = false;
	
public:

	/** Called before initialization occurs (ie. when the recording button is pressed and before the countdown starts) */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderPreInitialize TakeRecorderPreInitialize;

	/** called when take recorder is initializing. */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderInitialized TakeRecorderInitialized;
	
	/** Called when take recorder is started */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderStarted TakeRecorderStarted;

	/** Called when take recorder is stopped */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderStopped TakeRecorderStopped;

	/** Called when take recorder has finished */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderFinished TakeRecorderFinished;

	/** Called when take recorder is cancelled */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderCancelled TakeRecorderCancelled;

	/** Called when a marked frame is added to take recorder */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderMarkedFrameAdded TakeRecorderMarkedFrameAdded;

	/** Called when a take recorder slate changes. */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderSlateChanged TakeRecorderSlateChanged;

	/** Called when a take recorder take number changes. */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FTakeRecorderTakeNumberChanged TakeRecorderTakeNumberChanged;
	
	/** Multicast delegate when any source has been added. */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FOnTakeRecorderSourceAddedDynamic TakeRecorderSourceAdded;

	/** Multicast delegate when any source has been removed. */
	UPROPERTY(BlueprintAssignable, Category=TakeRecorder)
	FOnTakeRecorderSourceRemovedDynamic TakeRecorderSourceRemoved;
};
