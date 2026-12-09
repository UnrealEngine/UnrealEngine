// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ScriptInterface.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"

// UnrealEd
#include "TickableEditorObject.h"

// CharacterEditState
#include "LightingEnvironments/CharacterLightingEnvironmentState.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"

// CharacterEditToolsEditor
#include "LightingEnvironments/ICharacterLightingEnvironmentStorageProvider.h"

#include "CharacterLightingEnvironmentTool.generated.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class AActor;
class UWorld;
class ULevel;
class ULevelStreaming;
class UCharacterLightingEnvironmentConfig;
class FTokenizedMessage;
class ICharacterLightingCameraProvider;

/** Surfaces a tokenized message (warning/error) about the lighting environment; if unbound the tool logs it. */
DECLARE_DELEGATE_OneParam(FOnLightingEnvironmentError, TSharedRef<FTokenizedMessage> /*Message*/);

/**
 * Streams a UCharacterLightingEnvironmentConfig's scenarios (or a custom environment level) into a
 * preview world, switches between them, and drives the light-rig / background actor interfaces. The
 * host owns the world; the tool owns only streaming state. One environment active at a time (scenario
 * or custom preset, keyed by Name in the working state); tracked rotation/colour re-apply on switch.
 * WORLD-OPTIONAL: Initialize() seeds provider + state without streaming; SetPreviewWorld() attaches a
 * world to render, SetPreviewWorld(nullptr) detaches but keeps state (so it works headless).
 */
UCLASS(MinimalAPI, Transient)
class UCharacterLightingEnvironmentTool
	: public UCharacterEditToolBase
	, public FTickableEditorObject
{
	GENERATED_BODY()

public:
	//~ Setup
	/** Everything the tool needs to function, supplied once via Initialize(). */
	struct FInitParams
	{
		/** The scenario set the tool streams (post-process base + scenarios). May be null. */
		UCharacterLightingEnvironmentConfig* Config = nullptr;

		/** Storage provider supplying the user-authored custom lighting environments. */
		TScriptInterface<ICharacterLightingEnvironmentStorageProvider> Provider;

		/** Initial edit-state seeded into the tool's working copy (e.g. the value persisted on the edited asset). */
		FCharacterLightingEnvironmentState InitialState;

		/** Identifier the host assigns to disambiguate multiple tool instances (e.g. in a context store). */
		FName ToolName;
	};

	/** Seeds provider + initial state; streams nothing. Call once; the provider must outlive the tool. */
	UE_API void Initialize(const FInitParams& InParams);

	//~ Preview world (attach a world to render the current state; detach to stop rendering)
	/** Attaches the preview world (streams the set + current environment) or, when null, detaches and tears down streaming while keeping state. Broadcasts OnChanged. */
	UE_API void SetPreviewWorld(UWorld* InWorld);

	/** The currently-attached preview world, or null when detached. */
	UE_API UWorld* GetPreviewWorld() const;

	/** True when a preview world is attached (i.e. the tool is streaming/rendering). */
	UE_API bool HasPreviewWorld() const;

	//~ Environment set / scenarios
	/** The environment set supplied by the provider (may be null if none / since collected). */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API UCharacterLightingEnvironmentConfig* GetEnvironmentSet() const;

	/**
	 * Shows the scenario with this Name and clears any custom environment; returns true if found. Python uses
	 * ScriptSetActiveScenario under this name instead.
	 */
	UFUNCTION(BlueprintCallable, meta = (ScriptNoExport), Category = "CharacterEdit|Lighting Environment")
	UE_API bool SetActiveScenario(FName ScenarioName);

	/**
	 * The Name of the active set scenario, or NAME_None when a custom environment is active (or none). Python uses
	 * ScriptGetActiveScenario under this name instead.
	 */
	UFUNCTION(BlueprintPure, meta = (ScriptNoExport), Category = "CharacterEdit|Lighting Environment")
	UE_API FName GetActiveScenario() const;

	/**
	 * For scripts: SetActiveScenario as one undoable edit, raising a script error, which lists the valid names, for a
	 * name GetScenarioNames doesn't offer, and when the tool no longer edits a character.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "SetActiveScenario"), Category = "CharacterEdit|Lighting Environment")
	UE_API void ScriptSetActiveScenario(FName ScenarioName);

	/** For scripts: GetActiveScenario, raising a script error when the tool no longer edits a character. */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetActiveScenario"), Category = "CharacterEdit|Lighting Environment")
	UE_API FName ScriptGetActiveScenario() const;

	/**
	 * For scripts: the Names of the set's scenarios that SetActiveScenario can show, leaving out any without a level and
	 * any that share a Name with a custom environment, which a saved selection would resolve to instead.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Lighting Environment")
	UE_API TArray<FName> GetScenarioNames() const;

	//~ Custom environment (a provider preset streamed in place of the set's scenarios)
	/** Unloads the active custom environment and returns to the set's default scenario. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void ClearCustomEnvironment();

	/** True if a custom environment is currently active. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API bool IsCustomEnvironmentActive() const;

	/** Active environment's level path (custom env if active, else the active scenario's level); null when neither. */
	UE_API FSoftObjectPath GetActiveEnvironmentLevel() const;

	/** True if PackageName matches a streaming level of the active custom environment (for asset-reload filtering). */
	UE_API bool IsCustomEnvironmentPackage(FName PackageName) const;

	//~ Custom environment library (the selectable presets, backed by the provider)
	/** The custom lighting environments available from the provider (empty when no provider is set). */
	UE_API TConstArrayView<FCharacterLightingScenario> GetCustomLightingEnvironments() const;

	/** Streams the custom environment whose provider entry Name matches; returns true if found. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API bool SetActiveCustomEnvironmentByName(FName InName);

	/** Name of the active custom environment (matched against the provider entries); NAME_None when none is active. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API FName GetActiveCustomEnvironmentName() const;

	/** Adds a custom lighting environment via the provider, then notifies observers. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void AddCustomLightingEnvironment(const FCharacterLightingScenario& InEnvironment);

	/** Removes a custom lighting environment via the provider (clearing it first if active), then notifies observers. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void RemoveCustomLightingEnvironment(FName InName);

	//~ Actor ops (operate on actors implementing the environment interfaces in the active environment)
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void SetLightRigRotation(float InRotation);

	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void SetBackgroundColor(const FLinearColor& InBackgroundColor);

	/** Live slider drag: applies rotation to preview actors only (no State write/commit). SetLightRigRotation commits at drag end. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void PreviewLightRigRotation(float InRotation);

	/** Live colour drag: applies colour to preview actors only (no State write/commit). SetBackgroundColor commits at drag end. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Lighting Environment")
	UE_API void PreviewBackgroundColor(const FLinearColor& InBackgroundColor);

	//~ Camera-relative light rig tracking (the tool ticks itself and pulls camera state from a provider)
	/** Registers (or clears with nullptr) the camera provider the tool ticks against to follow camera yaw. The host owns it and MUST clear it before destroying it. */
	UE_API void SetCameraProvider(ICharacterLightingCameraProvider* InProvider);

	//~ Begin FTickableEditorObject interface
	UE_API virtual void Tick(float DeltaTime) override;
	UE_API virtual ETickableTickType GetTickableTickType() const override;
	UE_API virtual bool IsTickable() const override;
	UE_API virtual TStatId GetStatId() const override;
	//~ End FTickableEditorObject interface

	//~ State (the tool owns the working copy; the host persists it and supplies undo)
	/** The tool's current working edit-state. The host copies this out on OnCommitted to persist it. */
	UE_API const FCharacterLightingEnvironmentState& GetState() const;

	/** Replaces the working state and reconciles the preview (no transaction, no OnCommitted). For seed/restore; undo/redo bypass this and go via PostEditUndo(). */
	UE_API void SetState(const FCharacterLightingEnvironmentState& InState);

	/** True if the active environment has an actor implementing ICharacterEnvironmentLightRig. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API bool HasLightRig() const;

	/** True if the active environment has an actor implementing ICharacterLightingEnvironmentBackground. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API bool HasBackground() const;

	//~ Queries
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API float GetLightRigRotation() const;

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API FLinearColor GetBackgroundColor() const;

	/** Active environment's display name (custom env's Name, else the scenario's DisplayName/Name); empty when none. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Lighting Environment")
	UE_API FText GetActiveEnvironmentDisplayName() const;

	//~ Optional delegates (keep policy/messaging out of the tool)
	FOnLightingEnvironmentError OnError;

private:
	//~ Streaming primitives
	/** Streams the post-process base + all scenarios, then shows the persisted or default scenario. */
	void LoadEnvironmentSet(UCharacterLightingEnvironmentConfig* InSet);
	ULevelStreaming* LoadLevel(const FSoftObjectPath& LevelPath, const FTransform& LevelTransform = FTransform::Identity);
	void LoadPostProcessScenario(const FSoftObjectPath& BaseLevelPath);
	void LoadLightingScenarios(TConstArrayView<FSoftObjectPath> LevelPaths);
	void AddResidentLevels(TConstArrayView<FSoftObjectPath> LevelPaths);
	void SetPostProcessVisible(bool bVisible);
	/** Unstreams everything the tool added and clears streaming bookkeeping; leaves state untouched. */
	void TearDownPreview();
	/** True when the active environment resolves to a custom preset (custom wins over a same-named scenario). */
	bool IsActiveEnvironmentCustom() const;
	/** Makes only the matching scenario level visible (skips post-process levels); true if found. */
	bool ShowOnlyScenarioLevel(const FString& LevelAssetName);
	/** Hides every scenario streaming level (post-process base and custom-env levels are left untouched). */
	void HideAllScenarioLevels();
	void Flush();

	//~ Custom environment internals
	//~Begin UCharacterEditToolBase interface
	/** Undo restored State; reconcile the streamed levels + actors to it (delegates to ReconcilePreviewToState). */
	virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

	/** Reconciles the preview to the current State (re-streams only if the environment differs, then re-applies rotation/colour). No transaction/commit. Used by SetState() and PostEditUndo(). */
	void ReconcilePreviewToState();
	/** Restores the persisted environment (custom preset or set scenario) named in the state, else shows the set's default scenario. */
	void RestorePersistedEnvironment();
	/** Streams the named provider preset as the active environment, hiding the set's scenarios + post-process base. */
	void SetCustomEnvironment(FName InName, const FSoftObjectPath& EnvironmentPath);
	void LoadCustomEnvironmentLevels(const FSoftObjectPath& EnvironmentPath);
	void UnloadCustomEnvironmentLevels();
	void LoadLevelInstanceSubLevelsRecursive(ULevel* InLoadedLevel);
	void LoadLevelInstanceSubLevelsRecursive(ULevel* InLoadedLevel, const FTransform& InParentTransform, TArray<AActor*>& OutActorsToDestroy);

	/** Resolves a scenario Name to its level asset name via the loaded set; empty if not found. */
	FString ResolveScenarioLevelAssetName(FName ScenarioName) const;

	/** Parent of the first light-rig actor (or null). Camera-relative tracking rotates this parent; the rig's own SetRotation is independent. */
	AActor* FindLightRigParentActor() const;
	/** Applies a per-tick camera yaw/pitch to the light-rig parent: shortest-arc delta, new-parent baselining, gimbal-lock guard. From Tick(). */
	void UpdateLightRigParentRotation(double InWorldCameraYaw, double InWorldCameraPitch, bool bIsViewportSettled);
	/** Captures the light-rig parent's rotation (unset if none), to carry the camera-relative angle across an environment swap. */
	TOptional<FRotator> CaptureLightRigParentRotation() const;
	/** Sets the world-space rotation of the active environment's light-rig parent actor, if one exists (no-op otherwise). */
	void SetLightRigParentRotation(const FRotator& InRotation);
	/** Drops cached tracking state so the next tick re-baselines. Called on environment switch, provider change, and world detach. */
	void ResetCameraRelativeLightingTracking();

	/** Applies the given light rotation to the active environment's light-rig actors (no state tracking, no notification). */
	void ApplyLightRotationToActors(float InRotation);
	/** Applies the given background colour to the active environment's background actors (no state tracking, no notification). */
	void ApplyBackgroundColorToActors(const FLinearColor& InBackgroundColor);
	/** Re-applies the tracked light rotation + background colour to the active environment. */
	void ReapplyActiveActorState();

	void ReportError(TSharedRef<FTokenizedMessage> Message) const;

private:

	// All members are VisibleAnywhere for a debug details panel. Only State is transacted (the tool is
	// RF_Transactional); the rest are NonTransactional host back-references or live streaming bookkeeping that
	// ReconcilePreviewToState() owns — letting undo rewind them would fight that reconcile.

	/** Working edit-state and source of truth for the preview (active environment, rotation, colour). The host mirrors GetState() onto the asset on OnCommitted; transacted so undo restores it and calls PostEditUndo(). */
	UPROPERTY(VisibleAnywhere, Category = "Lighting Environment")
	FCharacterLightingEnvironmentState State;

	/** When true (default), rotates the light-rig parent to follow camera yaw; when false the parent stays at its authored rotation and the tool doesn't tick. */
	UPROPERTY(EditAnywhere, NonTransactional, Category = "Lighting Environment")
	bool bEnableLightRigCameraTracking = true;

	/** Preview world the levels stream into. Owned by the consuming editor's FPreviewScene; held weakly so the tool never keeps it alive. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TWeakObjectPtr<UWorld> PreviewWorld;

	/** The scenario set streamed by the tool (post-process base + scenarios); supplied via Initialize. May be null. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TObjectPtr<UCharacterLightingEnvironmentConfig> EnvironmentSet;

	/** The storage provider supplying the user-authored custom lighting environments (set by the host; may be null). */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TScriptInterface<ICharacterLightingEnvironmentStorageProvider> LightingEnvironmentStorageProvider;

	/** Environment actually streamed right now. NonTransactional so undo doesn't rewind it, letting ReconcilePreviewToState() re-stream only when the restored State differs from what's on screen. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	FName StreamedEnvironmentName;

	/** True while State names the default scenario only because the persisted environment could not be shown. Nothing was committed, so the host still holds the persisted name. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	bool bIsShowingFallbackScenario = false;

	/** Post-process base levels (kept resident, toggled visible). Owned by the preview world. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TArray<TObjectPtr<ULevelStreaming>> PostProcessLevels;

	/** Streaming levels of the active custom environment; non-empty exactly when one is active. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TArray<TWeakObjectPtr<ULevelStreaming>> SelectedCustomLightingEnvStreamingLevels;

	/** Levels that are streamed once at startup and only toggled (never temp-unloaded). */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TSet<FSoftObjectPath> ResidentLevelPaths;

	//~ Camera-relative tracking state. All NonTransactional: transient per-tick state, not part of the edit state.

	/** Light-rig parent being tracked; re-resolved each tick. When it changes, the next tick re-baselines (no delta) to preserve the new level's authored rotation. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	TWeakObjectPtr<AActor> WeakLightRigParent;

	/** World-space camera yaw observed on the previous tracked tick, used to compute the shortest-arc per-tick delta. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	double LastCameraYaw = 0.0;

	/** False until a baseline camera yaw has been captured for the current parent; gates delta application. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	bool bHasPrevCameraYaw = false;

	/** Host-owned camera provider pulled from while ticking. Raw; the host clears it before destroying it. */
	ICharacterLightingCameraProvider* CameraProvider = nullptr;
};

#undef UE_API
