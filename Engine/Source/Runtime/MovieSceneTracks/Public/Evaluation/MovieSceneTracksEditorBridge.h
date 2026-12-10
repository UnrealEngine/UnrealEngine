// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/Function.h"

class AActor;
class UWorld;
struct FPostProcessSettings;

namespace UE::MovieScene
{

/**
 * Opaque handle to an editor viewport client (FEditorViewportClient/FLevelEditorViewportClient).
 *
 * MovieSceneTracks is a runtime module and must not depend on UnrealEd, so it never sees the real
 * viewport client type. It only ever shuffles these handles around and hands them back to the
 * bridge implementation (which lives in UnrealEd) to perform the actual viewport operations.
 *
 * This is a complete (non-forward-declared) type so it can be used as a TSet/TMap key and as a
 * pre-animated storage KeyType without needing trait specializations.
 */
struct FMovieSceneEditorViewportHandle
{
	void* Ptr = nullptr;

	FMovieSceneEditorViewportHandle() = default;
	explicit FMovieSceneEditorViewportHandle(void* InPtr) : Ptr(InPtr) {}

	explicit operator bool() const { return Ptr != nullptr; }
	bool operator==(const FMovieSceneEditorViewportHandle& Other) const { return Ptr == Other.Ptr; }
	bool operator!=(const FMovieSceneEditorViewportHandle& Other) const { return Ptr != Other.Ptr; }

	friend uint32 GetTypeHash(const FMovieSceneEditorViewportHandle& Handle) { return ::GetTypeHash(Handle.Ptr); }
};

/**
 * Parameter struct passed to MovieSceneTracks view-modifier callbacks.
 *
 * Mirrors UnrealEd's FEditorViewportViewModifierParams using only Engine/Core types. The bridge
 * implementation in UnrealEd is responsible for copying values to/from the real
 * FEditorViewportViewModifierParams.
 */
struct FMovieSceneEditorViewModifierParams
{
	/** The viewport being modified. */
	FMovieSceneEditorViewportHandle Viewport;

	/** View information, modified in place by the callback. */
	FMinimalViewInfo ViewInfo;

	/** Adds a post-process blend that the bridge implementation will forward to the real viewport params. */
	void AddPostProcessBlend(const FPostProcessSettings& Settings, float Weight)
	{
		PostProcessSettings.Add(Settings);
		PostProcessBlendWeights.Add(Weight);
	}

	/** Accessors used by the bridge implementation to forward the accumulated blends. */
	const TArray<FPostProcessSettings>& GetPostProcessSettings() const { return PostProcessSettings; }
	const TArray<float>& GetPostProcessBlendWeights() const { return PostProcessBlendWeights; }

private:
	TArray<FPostProcessSettings> PostProcessSettings;
	TArray<float> PostProcessBlendWeights;
};

/** Callback invoked (by the bridge implementation) to let MovieSceneTracks modify an editor viewport's view. */
using FMovieSceneEditorViewModifierCallback = TFunction<void(FMovieSceneEditorViewModifierParams&)>;

/**
 * Provider interface for the editor-only viewport/GEditor operations needed by MovieSceneTracks.
 *
 * Implemented in UnrealEd and registered at module startup via SetMovieSceneTracksEditorBridge.
 * All methods take/return MovieScene/Engine/Core types only - never UnrealEd types - so that
 * MovieSceneTracks has no UnrealEd dependency. Viewport clients are referenced through the opaque
 * FMovieSceneEditorViewportHandle.
 *
 * The cut/shake math stays in MovieSceneTracks; this interface only abstracts the editor coupling.
 */
class IMovieSceneTracksEditorBridge
{
public:
	virtual ~IMovieSceneTracksEditorBridge() = default;

	// --- Global editor state ---

	/** Whether the editor is currently simulating (GEditor->bIsSimulatingInEditor). */
	virtual bool IsSimulatingInEditor() const = 0;

	/** Whether there is at least one selected actor (GEditor->GetSelectedActorCount() > 0). */
	virtual bool HasSelectedActors() const = 0;

	/** Returns the current set of level editor viewport clients as opaque handles. */
	virtual void GetLevelViewportClients(TArray<FMovieSceneEditorViewportHandle>& OutViewports) const = 0;

	// --- Level-viewport-list change notifications ---

	/** Registers a delegate fired when the level viewport client list changes; returns its handle. */
	virtual FDelegateHandle AddLevelViewportClientListChanged(TFunction<void()> Callback) = 0;
	/** Unregisters a previously registered viewport-list-changed delegate. */
	virtual void RemoveLevelViewportClientListChanged(FDelegateHandle Handle) = 0;

	// --- Object-movement notifications (GEditor->OnBeginObjectMovement/OnEndObjectMovement) ---

	virtual FDelegateHandle AddBeginObjectMovement(TFunction<void()> Callback) = 0;
	virtual void RemoveBeginObjectMovement(FDelegateHandle Handle) = 0;
	virtual FDelegateHandle AddEndObjectMovement(TFunction<void()> Callback) = 0;
	virtual void RemoveEndObjectMovement(FDelegateHandle Handle) = 0;

	// --- View-modifier registration (FEditorViewportClient::ViewModifiers) ---

	/** Registers a view-modifier callback on the given viewport, keyed by Owner for later removal. */
	virtual void RegisterViewModifier(FMovieSceneEditorViewportHandle Viewport, const void* Owner, FMovieSceneEditorViewModifierCallback Callback) = 0;
	/** Removes all view-modifier callbacks registered by Owner on the given viewport. */
	virtual void UnregisterViewModifier(FMovieSceneEditorViewportHandle Viewport, const void* Owner) = 0;

	// --- Per-viewport queries ---

	virtual UWorld* GetViewportWorld(FMovieSceneEditorViewportHandle Viewport) const = 0;
	virtual bool HasValidViewMode(FMovieSceneEditorViewportHandle Viewport) const = 0;
	virtual bool AllowsCinematicControl(FMovieSceneEditorViewportHandle Viewport) const = 0;
	virtual bool IsLockedToCinematic(FMovieSceneEditorViewportHandle Viewport) const = 0;
	virtual bool IsLockedToActor(FMovieSceneEditorViewportHandle Viewport, const AActor* Actor) const = 0;
	/** Whether the cinematic actor lock is explicitly null (not just unset). */
	virtual bool IsCinematicActorLockExplicitlyNull(FMovieSceneEditorViewportHandle Viewport) const = 0;

	virtual FVector GetViewLocation(FMovieSceneEditorViewportHandle Viewport) const = 0;
	virtual FRotator GetViewRotation(FMovieSceneEditorViewportHandle Viewport) const = 0;
	/** Returns the runtime ViewFOV value of the viewport. */
	virtual float GetViewFOV(FMovieSceneEditorViewportHandle Viewport) const = 0;
	/** Returns the configured FOVAngle of the viewport. */
	virtual float GetFOVAngle(FMovieSceneEditorViewportHandle Viewport) const = 0;

	// --- Per-viewport mutations ---

	virtual void SetViewLocation(FMovieSceneEditorViewportHandle Viewport, const FVector& Location) = 0;
	virtual void SetViewRotation(FMovieSceneEditorViewportHandle Viewport, const FRotator& Rotation) = 0;
	virtual void SetViewFOV(FMovieSceneEditorViewportHandle Viewport, float FOV) = 0;
	virtual void SetCinematicActorLock(FMovieSceneEditorViewportHandle Viewport, AActor* Actor) = 0;
	virtual void SetActorLock(FMovieSceneEditorViewportHandle Viewport, AActor* Actor) = 0;
	virtual void SetLockedCameraView(FMovieSceneEditorViewportHandle Viewport, bool bLocked) = 0;
	virtual void SetAspectRatio(FMovieSceneEditorViewportHandle Viewport, float AspectRatio) = 0;
	/** Ensures the viewport uses a perspective projection (sets LVT_Perspective if not already). */
	virtual void EnsurePerspectiveViewportType(FMovieSceneEditorViewportHandle Viewport) = 0;
	virtual void RemoveCameraRoll(FMovieSceneEditorViewportHandle Viewport) = 0;
	virtual void SetIsCameraCut(FMovieSceneEditorViewportHandle Viewport) = 0;
	virtual void UpdateViewForLockedActor(FMovieSceneEditorViewportHandle Viewport) = 0;
	virtual void Invalidate(FMovieSceneEditorViewportHandle Viewport) = 0;
	/** Invalidates hit proxies on the viewport if it has a valid Viewport (used after a cut while actors are selected). */
	virtual void InvalidateHitProxy(FMovieSceneEditorViewportHandle Viewport) = 0;
};

/** Sets the global MovieSceneTracks editor bridge (called by UnrealEd at module startup; null on shutdown). */
MOVIESCENETRACKS_API void SetMovieSceneTracksEditorBridge(IMovieSceneTracksEditorBridge* InBridge);

/** Returns the global MovieSceneTracks editor bridge, or null if no editor module is loaded. */
MOVIESCENETRACKS_API IMovieSceneTracksEditorBridge* GetMovieSceneTracksEditorBridge();

}  // namespace UE::MovieScene

#endif  // WITH_EDITOR
