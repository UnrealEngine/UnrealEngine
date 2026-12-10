// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class ULevel;
class FViewport;

using FOnPostBugItGoCalledDelegate = TMulticastDelegate<void(const FVector& /*Loc*/, const FRotator& /*Rot*/)>;

/**
 * Editor-side viewport / BSP-rebuild / pivot operations callable from the runtime Engine module.
 *
 * NOTE: PrepareAudioDebugViewport finds the editor viewport client whose world matches World,
 * toggles the audio-debug realtime override on it, and returns its FViewport* so the caller can
 * draw into it.
 */
class IEditorViewportProvider
{
public:
	virtual ~IEditorViewportProvider() = default;

	/** GEditor->RedrawLevelEditingViewports(bInvalidateHitProxies). */
	virtual void RedrawLevelEditingViewports(bool bInvalidateHitProxies = true) = 0;

	/** GEditor->RedrawAllViewports(bInvalidateHitProxies). */
	virtual void RedrawAllViewports(bool bInvalidateHitProxies = true) = 0;

	/** GEditor->RebuildAlteredBSP(). */
	virtual void RebuildAlteredBSP() = 0;

	/** GEditor->RebuildLevel(Level). */
	virtual void RebuildLevel(ULevel& Level) = 0;

	/** GEditor->RebuildStaticNavigableGeometry(Level). */
	virtual void RebuildStaticNavigableGeometry(ULevel* Level) = 0;

	/** GEditor->SetPivot(NewPivot, bSnapPivotToGrid, bIgnoreAxis, bAssignPivot). */
	virtual void SetPivot(FVector NewPivot, bool bSnapPivotToGrid, bool bIgnoreAxis, bool bAssignPivot = false) = 0;

	/** GUnrealEd->SetPivotMovedIndependently(bMovedIndependently). */
	virtual void SetPivotMovedIndependently(bool bMovedIndependently) = 0;

	/**
	 * Whether the active level-editing viewport is currently a Simulate-In-Editor viewport.
	 * Replaces the WorldPartition hot check
	 *   GEditor->bIsSimulatingInEditor && GCurrentLevelEditingViewportClient
	 *     && GCurrentLevelEditingViewportClient->IsSimulateInEditorViewport()
	 * (GCurrentLevelEditingViewportClient / FLevelEditorViewportClient are UnrealEd types).
	 */
	virtual bool IsActiveViewportSimulateInEditor() const = 0;

	/**
	 * Active level-editing viewport camera transform (GCurrentLevelEditingViewportClient
	 * GetViewLocation()/GetViewRotation()). Returns false if there is no active level-editing
	 * viewport client. Used by WorldPartition to seed the SIE streaming source.
	 */
	virtual bool GetActiveViewportViewTransform(FVector& OutViewLocation, FRotator& OutViewRotation) const = 0;

	/**
	 * UEditorEngine::OnPostBugItGoCalled() delegate (UEditorEngine-only; UEngine has no equivalent).
	 * Returned by reference so callers keep the AddUObject(this,&Fn) / RemoveAll(this) pattern.
	 * (UEngine-hosted editor delegates -- OnLevelActorDeleted / OnEditorClose -- are NOT here;
	 * Engine call sites reach those directly via GEngine.)
	 */
	virtual FOnPostBugItGoCalledDelegate& OnPostBugItGoCalled() = 0;

	/** GEditor->BroadcastHLODTransitionScreenSizeChanged(). */
	virtual void BroadcastHLODTransitionScreenSizeChanged() = 0;

	/** GEditor->BroadcastHLODLevelsArrayChanged(). */
	virtual void BroadcastHLODLevelsArrayChanged() = 0;

	/**
	 * AudioDebug operation abstraction. Finds the editor level-viewport client whose world == World,
	 * applies (bEnable) / clears the named realtime override, and returns that viewport's FViewport*
	 * (or nullptr if no matching editor viewport). SystemDisplayName is the realtime-override key.
	 */
	virtual FViewport* PrepareAudioDebugViewport(UWorld* World, const FText& SystemDisplayName, bool bEnable) = 0;

	/**
	 * Nanite picking abstraction. Reads the active level-editing viewport's cursor state
	 * (GCurrentLevelEditingViewportClient->Viewport). Sets OutMousePos to the current mouse
	 * position and OutScreenSize to the viewport size, and returns true if there is an active
	 * level-editing viewport with a visible cursor (caller treats that as a valid mouse position).
	 * OutScreenSize is populated whenever there is an active viewport, even when the cursor is hidden.
	 * (GCurrentLevelEditingViewportClient / FLevelEditorViewportClient are UnrealEd types.)
	 */
	virtual bool GetNaniteDebugMousePos(FVector2f& OutMousePos, FIntPoint& OutScreenSize) const = 0;
};

ENGINE_API void SetEditorViewportProvider(IEditorViewportProvider* InProvider);
ENGINE_API IEditorViewportProvider* GetEditorViewportProvider();

#endif // WITH_EDITOR
