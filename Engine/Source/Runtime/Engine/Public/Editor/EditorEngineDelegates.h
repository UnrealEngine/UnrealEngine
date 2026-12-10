// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Delegates/Delegate.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "UObject/ObjectSaveContext.h"

class AActor;
class UFactory;
class UPackage;
class UWorld;
class FText;

/**
 * Editor-triggered events that the Engine module itself needs to observe or broadcast.
 */

namespace UE::Editor::PIE
{
	/** PIE event delegate (Params: bool bIsSimulating). */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPIEEvent, const bool);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPIEStartupFailed, const FText&);

	/** Sent when a PIE session has been requested to Start. */
	extern ENGINE_API FOnPIEEvent OnStart;
	/** Sent when a PIE session is beginning (before we decide if PIE can run). */
	extern ENGINE_API FOnPIEEvent OnPreBegin;
	/** Sent when a PIE session is beginning (but hasn't actually started yet). */
	extern ENGINE_API FOnPIEEvent OnBegin;
	/** Sent when a PIE session has fully started and after BeginPlay() has been called. */
	extern ENGINE_API FOnPIEEvent OnPostStarted;
	/** Sent when PIE initialization or startup fails, before the failed session is cleaned up. */
	extern ENGINE_API FOnPIEStartupFailed OnStartupFailed;
	/** Sent when a PIE session is ending, before anything else happens. */
	extern ENGINE_API FOnPIEEvent OnPreEnd;
	/** Sent when a PIE session is ending. */
	extern ENGINE_API FOnPIEEvent OnEnd;
	/** Sent when a PIE session has completely shutdown. */
	extern ENGINE_API FOnPIEEvent OnShutdown;
	/** Sent when a PIE session is paused. */
	extern ENGINE_API FOnPIEEvent OnPause;
	/** Sent when a PIE session is resumed. */
	extern ENGINE_API FOnPIEEvent OnResume;
	/** Sent when a PIE session is single-stepped. */
	extern ENGINE_API FOnPIEEvent OnSingleStep;
	/** Sent just before the user switches between PIE and SIE (passes whether currently in SIE). */
	extern ENGINE_API FOnPIEEvent OnPreSwitchPIEandSIE;
	/** Sent after the user switches between PIE and SIE (passes whether currently in SIE). */
	extern ENGINE_API FOnPIEEvent OnSwitchPIEandSIE;
	/** Sent when a PIE session is cancelled. */
	extern ENGINE_API FSimpleMulticastDelegate OnCancel;
}

namespace UE::Editor::World
{
	/** Pre save world event (Params: UWorld* World, FObjectPreSaveContext ObjectSaveContext). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPreSaveWorldWithContext, UWorld*, FObjectPreSaveContext);

	/** Called before SaveWorld is processed. */
	extern ENGINE_API FOnPreSaveWorldWithContext OnPreSave;
}

namespace UE::Editor::Assets
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPackageDeleted, UPackage*);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnAssetsPreDelete, const TArray<UObject*>&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAddExtraObjectsToDelete, const TArray<UObject*>&, TSet<UObject*>&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnConfigureNewAsset, UFactory*);

	/** Called when one or more packages have been deleted through save. */
	extern ENGINE_API FOnPackageDeleted OnPackageDeleted;
	/** Called when the user requests certain assets be deleted (the user could still cancel). */
	extern ENGINE_API FOnAssetsPreDelete OnAssetsPreDelete;
	/** Called when deleting assets, to gather secondary assets that should also be deleted. */
	extern ENGINE_API FOnAddExtraObjectsToDelete OnAddExtraObjectsToDelete;
	/** Called when beginning configuration of a new asset. */
	extern ENGINE_API FOnConfigureNewAsset OnConfigureNewAsset;
}

namespace UE::Editor::Actors
{
	/** Triggered once AActor::EditorReplacedActor completes (Params: old actor, new actor). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEditorActorReplaced, AActor*, AActor*);

	/** Called when an actor is replaced by another one in the editor. */
	extern ENGINE_API FOnEditorActorReplaced OnReplaced;
}

namespace UE::Editor::Input
{
	/** Called when Action or Axis mappings have been changed. */
	extern ENGINE_API FSimpleMulticastDelegate OnActionAxisMappingsChanged;
	/** Called when UInputSettings::bEnableGestureRecognizer changes, to refresh available actions. */
	extern ENGINE_API FSimpleMulticastDelegate OnEnableGestureRecognizerChanged;
}

#endif // WITH_EDITOR
