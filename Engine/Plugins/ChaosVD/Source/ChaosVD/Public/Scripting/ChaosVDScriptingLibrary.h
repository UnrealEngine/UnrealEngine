// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"

#include "ChaosVDScriptingLibrary.generated.h"

class IDetailsView;

/** A property row of the CVD details panel. */
USTRUCT(BlueprintType)
struct FChaosVDScriptingDetailsRow
{
	GENERATED_BODY()

	/** Property names from the top of the panel down, joined by dots; array elements as Name[Index]. */
	UPROPERTY(BlueprintReadOnly, Category = "Chaos Visual Debugger")
	FString Path;

	/** The value as the panel formats it. */
	UPROPERTY(BlueprintReadOnly, Category = "Chaos Visual Debugger")
	FString Value;
};

/** A solver track of the recording shown in the CVD window. */
USTRUCT(BlueprintType)
struct FChaosVDScriptingSolverTrack
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Chaos Visual Debugger")
	int32 SolverId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Chaos Visual Debugger")
	FName Name;

	UPROPERTY(BlueprintReadOnly, Category = "Chaos Visual Debugger")
	bool bIsServer = false;

	/** The track's data is shown in the viewport (the eye button of the track). */
	UPROPERTY(BlueprintReadOnly, Category = "Chaos Visual Debugger")
	bool bVisible = false;
};

/**
 * Scripting access to the Chaos Visual Debugger window, for editor scripts and agent tools.
 *
 * Settings (the Show and Settings menus) are BlueprintType objects: get one with GetSettingsObject and change its
 * properties with set_editor_property in Python. This library covers what is not a settings object: the data
 * channels of the session the window targets, solver track visibility, the viewport camera, options and show flags,
 * and the rows of the details panel and the Constraint Inspector, which it can list and highlight.
 * Every function acts on the open CVD window and returns false (or nothing) when no CVD window is open.
 */
UCLASS(MinimalAPI)
class UChaosVDScriptingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	/** Returns the live settings object of a CVD settings class, e.g. ChaosVDParticleVisualizationColorSettings. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Settings")
	static CHAOSVD_API UObject* GetSettingsObject(UClass* SettingsClass);

	/** Names of the data channels of the session the CVD window targets, as listed in the Data Channels menu. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Data Channels")
	static CHAOSVD_API TArray<FString> GetDataChannelNames();

	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Data Channels")
	static CHAOSVD_API bool IsDataChannelEnabled(const FString& ChannelName);

	/** Asks the target session to enable or disable a data channel. The new state arrives asynchronously.
	 * @return false when the channel is unknown or cannot change state. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Data Channels")
	static CHAOSVD_API bool SetDataChannelEnabled(const FString& ChannelName, bool bEnabled);

	/** Solver tracks of the recording shown in the CVD window, sorted by id. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Playback")
	static CHAOSVD_API TArray<FChaosVDScriptingSolverTrack> GetSolverTracks();

	/** Shows or hides a solver track's data in the viewport, as the eye button of the track does. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Playback")
	static CHAOSVD_API bool SetSolverTrackVisible(int32 SolverId, bool bVisible);

	/** Property rows of the CVD details panel for the current selection, including collapsed ones, in display order. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Details")
	static CHAOSVD_API TArray<FChaosVDScriptingDetailsRow> GetDetailsRows();

	/** Highlights a property row of the CVD details panel and scrolls it into view, expanding its parents. The
	 * highlight stays until the next mouse click anywhere in the editor, or a call with an empty Property.
	 * @param Property  A row path, or its last names, e.g. "MV" or "MParticleVelocities.MV". Case-insensitive; when
	 *                  several rows end with it, the shortest path wins. Empty clears the highlight.
	 * @param bExpand   Also expand the row itself, to show the members of a struct.
	 * @param OutRow    The row that was highlighted; empty when clearing.
	 * @return false when there is no CVD window, nothing is selected, or no row matches. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Details")
	static CHAOSVD_API bool ShowDetailsProperty(const FString& Property, bool bExpand, FChaosVDScriptingDetailsRow& OutRow);

	/** Property rows of the CVD Constraint Inspector for the selected constraint, including collapsed ones. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Details")
	static CHAOSVD_API TArray<FChaosVDScriptingDetailsRow> GetConstraintDetailsRows();

	/** Highlights a property row of the CVD Constraint Inspector, as ShowDetailsProperty does for the details panel.
	 * @return false when the Constraint Inspector is closed, inspects nothing, or no row matches. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Details")
	static CHAOSVD_API bool ShowConstraintDetailsProperty(const FString& Property, bool bExpand, FChaosVDScriptingDetailsRow& OutRow);

	/** Property rows of a details view, as GetDetailsRows lists them for the CVD details panel. */
	static CHAOSVD_API TArray<FChaosVDScriptingDetailsRow> GetDetailsRowsFromView(const IDetailsView& DetailsView);

	/** Index of the path that ShowDetailsProperty picks for Property, or INDEX_NONE. */
	static CHAOSVD_API int32 FindDetailsRowIndex(TConstArrayView<FString> Paths, const FString& Property);

	/** Places the viewport camera at Location, pointing at LookAt.
	 * @return false when there is no CVD viewport or LookAt is at Location. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool SetViewportCamera(const FVector& Location, const FVector& LookAt);

	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool GetViewportCamera(FVector& OutLocation, FRotator& OutRotation);

	/** Viewport option: keep the camera on the selected object while playing. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool SetFollowSelectedObject(bool bFollow);

	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool IsFollowingSelectedObject();

	/** Viewport option: allow selecting translucent geometry with a click. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool SetAllowTranslucentSelection(bool bAllow);

	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool IsTranslucentSelectionAllowed();

	/** Viewport option: play back at a fixed frame rate instead of the recorded one.
	 * @param TargetFrameRate  Frames per second to use. <= 0 keeps the current target. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool SetPlaybackFrameRateOverride(bool bEnabled, int32 TargetFrameRate = 0);

	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool IsPlaybackFrameRateOverridden();

	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API int32 GetPlaybackFrameRateOverride();

	/** Sets an engine show flag of the CVD viewport by name, e.g. "Grid", "Fog", "Translucency".
	 * @return false when there is no flag of that name. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool SetViewportShowFlag(const FString& FlagName, bool bEnabled);

	/** @return false when there is no flag of that name, or it is off. */
	UFUNCTION(BlueprintCallable, Category = "Chaos Visual Debugger|Viewport")
	static CHAOSVD_API bool IsViewportShowFlagEnabled(const FString& FlagName);
};
