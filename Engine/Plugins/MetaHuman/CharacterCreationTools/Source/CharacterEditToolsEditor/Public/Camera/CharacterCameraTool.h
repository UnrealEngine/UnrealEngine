// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Vector.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"

// UnrealEd
#include "TickableEditorObject.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/ScriptInterface.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"

#include "CharacterCameraTool.generated.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class ICharacterCameraViewportController;
class ICharacterCameraFocusTargetProvider;
class UCharacterCameraConfig;
struct FCharacterCameraFocusBounds;

/**
 * Standalone state tool abstracting a character editor's camera. The viewport client still owns the camera; the
 * tool commands it through ICharacterCameraViewportController and ticks to pull live state back so UI stays in
 * sync. Framing geometry comes from an ICharacterCameraFocusTargetProvider, keeping the tool framework-agnostic.
 * Controller and provider are optional, attached after Initialize(); the host must clear them before destroying them.
 */
UCLASS(MinimalAPI, Transient)
class UCharacterCameraTool
	: public UCharacterEditToolBase
	, public FTickableEditorObject
{
	GENERATED_BODY()

public:
	//~ Setup
	struct FInitParams
	{
		/** Camera config defining the selectable framings and their policies. Required: must be a valid config. */
		TNotNull<UCharacterCameraConfig*> Config;

		/** Identifier the host assigns to disambiguate multiple tool instances (e.g. in a context store). */
		FName ToolName;

		/**
		 * Opts this host into Auto Frame: the framing menu offers a "Follow Tool Focus" toggle, ticked at session
		 * start, and RequestAutoFrame reframes while it is ticked. Off: no toggle and RequestAutoFrame does nothing.
		 * This is a host setting rather than a camera config setting because hosts can share one config (the Fort
		 * Character Creator and MHC both use DA_DefaultCameraConfig) while only some hosts drive RequestAutoFrame.
		 */
		bool bStartInAutoFrame = false;
	};

	/** Seeds state; touches no viewport. Call once. */
	UE_API void Initialize(const FInitParams& InParams);

	//~ Attach / detach (nullptr detaches; the host clears both before destroying them)
	/** Attaches (or clears with nullptr) the viewport client the tool commands + pulls camera state from. Does not frame immediately; arms the deferred initial framing applied on the first settled Tick. */
	UE_API void SetViewportController(ICharacterCameraViewportController* InController);

	/** Attaches (or clears with an empty interface) the geometry provider used to resolve per-frame focus bounds. Does not frame immediately; re-arms the deferred initial framing applied on the next settled Tick. Accepts any C++ or Blueprint object implementing the interface. */
	UE_API void SetFocusTargetProvider(TScriptInterface<ICharacterCameraFocusTargetProvider> InProvider);

	//~ Framing (the external control surface)
	/** Frames the camera on the named config frame and records it as the active (transient) framing. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void FocusOnFrame(FName InFrameName, bool bRotate = true, bool bInstant = false);

	/** Advances to the next framing in config order (wrapping). No-op if the config has no frames. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void CycleFrame();

	/** The name of the active camera framing (a key into the camera config's frames). */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Camera")
	UE_API FName GetActiveFrameName() const;

	/** The camera config supplying the selectable framings (may be null). */
	UE_API const UCharacterCameraConfig* GetConfig() const;

	//~ Auto framing (opt-in per host, see FInitParams::bStartInAutoFrame)
	/** Whether the host opted into Auto Frame, i.e. the framing menu offers the toggle. */
	UE_API bool IsAutoFrameAvailable() const;

	/** Whether Auto Frame is on: host requests (RequestAutoFrame) reframe the camera. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Camera")
	UE_API bool IsAutoFrameEnabled() const;

	/** Turns Auto Frame on or off. Turning it on frames the last requested frame. No-op unless IsAutoFrameAvailable(). */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void SetAutoFrameEnabled(bool bEnable);

	/**
	 * Asks for the frame that suits the host's current context (e.g. the active tool). While Auto Frame is on, frames it
	 * when it differs from the active frame, so manual navigation is kept until the request changes. Unknown frame names
	 * are ignored.
	 */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void RequestAutoFrame(FName InFrameName);

	/** Sets the world-space target used by FocusOnSelectedPoint. Does not change the active frame. */
	UE_API void SetSelectedPoint(const FVector& InPoint);

	/** Frames the camera on the last SetSelectedPoint target (transient; does not change the persisted frame). */
	UE_API void FocusOnSelectedPoint(bool bInstant = false);

	//~ Lens
	/** Sets the camera field of view (degrees). Transient — not persisted on the asset. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void SetFOV(float InFOV);

	/** The last observed / applied field of view (degrees). */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Camera")
	UE_API float GetFOV() const;

	//~ Camera settings (transient viewport settings, driven through the controller; not persisted)
	/** Sets the near clip plane distance. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void SetNearClipPlane(float InNearPlane);

	/** The current near clip plane distance. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Camera")
	UE_API float GetNearClipPlane() const;

	/** Sets the far clip plane override; 0 means infinite (no far clip). */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void SetFarClipPlane(float InFarPlane);

	/** The current far clip plane override; 0 means infinite. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Camera")
	UE_API float GetFarClipPlaneOverride() const;

	/** Enables/disables distance-scaled camera movement speed. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void SetUseDistanceScaledCameraSpeed(bool bEnable);

	/** Whether camera movement speed scales with distance to the look-at point. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Camera")
	UE_API bool IsUsingDistanceScaledCameraSpeed() const;

	/** Restores field of view and near/far clip planes to the viewport defaults. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Camera")
	UE_API void ResetCameraDefaults();

	//~ Begin FTickableEditorObject interface
	UE_API virtual void Tick(float DeltaTime) override;
	UE_API virtual ETickableTickType GetTickableTickType() const override;
	UE_API virtual bool IsTickable() const override;
	UE_API virtual TStatId GetStatId() const override;
	//~ End FTickableEditorObject interface

private:
	//~ Begin UCharacterEditToolBase interface
	/** Undo restored State; reconcile the viewport framing to it (delegates to ApplyFrameToViewport). */
	UE_API virtual void ReconcileAfterUndo() override;
	//~ End UCharacterEditToolBase interface

	/** Resolves the named config frame (policy + focus target), asks the provider for bounds, then drives the controller. */
	void ApplyFrameToViewport(FName InFrameName, bool bRotate, bool bInstant);

	/** Resolves a focus target's bounds via the provider; on an unsupported target, logs and retries the config fallback target. */
	bool ResolveFocusBounds(FName InFocusTarget, FCharacterCameraFocusBounds& OutBounds) const;

	/** Reframes the viewport to the current State without a transaction or commit (attach / seed / undo paths). */
	void ReconcileViewportToState();

private:

	/** Active framing (a key into the camera config's frames). Transient session state; not persisted or undoable. */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "Camera")
	FName ActiveFrameName;

	/** Last frame the host requested with RequestAutoFrame. None until the host requests one. */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "Camera")
	FName AutoFrameTarget;

	/** Whether the host opted into Auto Frame (set once by Initialize). */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "Camera")
	bool bAutoFrameAvailable = false;

	/** Whether Auto Frame is on. Transient session state; starts on for hosts that opt in. */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "Camera")
	bool bAutoFrameEnabled = false;

	/** Camera config supplying the selectable framings + policies; supplied via Initialize (non-null contract). Null only before Initialize has run. */
	UPROPERTY()
	TObjectPtr<UCharacterCameraConfig> Config;

	/** Optional world-space target for the SelectedPoint frame. */
	TOptional<FVector> SelectedPointFocusTarget;

	/** Last field of view observed from / applied to the controller; drives live-sync change detection. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	float CachedFOV = 0.0f;

	/** True once a settled camera state has been observed (gates the first sync broadcast). */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	bool bHasSyncedCameraState = false;

	/**
	 * True once the initial framing has been applied. Deferred until the viewport reports a settled size:
	 * framing fits the focus box to the viewport's size/aspect, which isn't valid until the viewport is
	 * realized (framing at attach time would leave the camera at the wrong distance).
	 */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Debug")
	bool bHasAppliedInitialFraming = false;

	/** Command target + live-state source: the viewport client. Host-owned; cleared before it is destroyed. */
	ICharacterCameraViewportController* ViewportController = nullptr;

	/** Geometry source for per-frame focus bounds. May be a C++ or Blueprint implementer; called through Execute_. */
	UPROPERTY()
	TScriptInterface<ICharacterCameraFocusTargetProvider> FocusTargetProvider;
};

#undef UE_API
