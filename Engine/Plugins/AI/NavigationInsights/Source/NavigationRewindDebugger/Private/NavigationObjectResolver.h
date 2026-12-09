// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class SWidget;
class ISceneOutliner;
class UObject;
class UWorld;

/** Where Focus goes: the Rewind cursor to Time when set, and the camera to Bounds when valid. */
struct FNavigationFocusTarget
{
	TOptional<double> Time;
	FBox Bounds = FBox(ForceInit);
	uint64 WorldId = 0;
};

/** Resolves sources in the Outliner's world using exact paths, replication IDs, or editor counterparts. */
class FNavigationObjectResolver
{
public:
	/** Finds the Outliner's editor-context world, checking its world item before at most 4096 tree entries. */
	static UWorld* GetOutlinerWorld(ISceneOutliner& Outliner);
	/** Resolves in the most recently used Outliner's world, or its automatic world when no Outliner is open. */
	static UObject* Resolve(const FString& Path);
	/**
	 * Resolves in the supplied world. Set bAllowEditorFallback false for runtime-spawned sources to require an exact live or replicated identity.
	 */
	static UObject* Resolve(const FString& Path, UWorld* EditorWorld, bool bAllowEditorFallback = true);
	static FString GetDisplayName(const FString& Path, const FString& RecordedName);
	/** Formats an already resolved source, preserving recorded-name fallback when Object is null. */
	static FString GetDisplayName(const FString& Path, const FString& RecordedName, const UObject* Object);
	/** Disable editor fallback when the recorded source was spawned at runtime. */
	static bool Select(const FString& Path, bool bAllowEditorFallback = true);
	static bool Select(UObject* Object);
	static bool CanSelect(const FString& Path);
	/**
	 * Seeks Time when set and frames Bounds after the first active level viewport becomes focusable.
	 * A newly sought replay camera cannot overwrite the inspection while its cursor stays unchanged.
	 */
	static void Focus(TOptional<double> Time, const FBox& Bounds, uint64 RecordedWorldId = 0);
	/** Executes Rewind's recorded-world preview action before framing a recorded pathfind. */
	static bool SelectRecordedWorld(uint64 RecordedWorldId);
	/** False while a game runs unpaused in the viewport, which then shows the player's camera. */
	static bool CanFocusCamera();
	/**
	 * Moves the camera for the last Focus at frame end. Only Replay camera mode needs a hold until the cursor moves.
	 */
	static void UpdatePendingFocus();
	/** Ends the camera hold when its session, tab, or module ends. */
	static void CancelPendingFocus();
	/** Whether an explicit camera inspection is holding the current replay cursor. */
	static bool HasPendingFocus();
	/** Adds the NavigationFocus row: the bounds, result and camera location of the last Focus. */
	static void CollectDiagnostics(TArray<FString>& OutLines);
	/** Focus and Select buttons for a recorded source; Select is disabled with the reason when the source is not in the shown world. */
	static TSharedRef<SWidget> MakeSourceActions(TOptional<double> Time, const FBox& Bounds, const FString& Path,
		bool bSpawnedAtRuntime, bool bShowSelect = true, bool bShowFocus = true);
	/** Like MakeSourceActions, for rows updated in place: GetTarget is read when Focus is clicked. */
	static TSharedRef<SWidget> MakeSourceActions(TFunction<FNavigationFocusTarget()> GetTarget, const FString& Path,
		bool bSpawnedAtRuntime, bool bShowSelect = true, bool bShowFocus = true);
};
