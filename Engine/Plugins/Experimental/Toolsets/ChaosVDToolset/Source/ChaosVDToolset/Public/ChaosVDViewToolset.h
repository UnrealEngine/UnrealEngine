// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"

#include "ChaosVDViewToolset.generated.h"

class FSubsystemCollectionBase;

/**
 * Chaos Visual Debugger (CVD) view toolset.
 *
 * Changes what the CVD window shows: the options of its Show and Settings menus (visualization flags, colors, debug
 * draw), the data channels of the session it targets, solver track visibility, viewport options and engine show flags.
 *
 * Typical workflow:
 *   1. CvdListSettings("Particle") to find the setting, e.g. ChaosVDParticleVisualizationDebugDrawSettings
 *      ParticleDataVisualizationFlags, and its current value and allowed values.
 *   2. CvdSetSetting() to change it, e.g. "+Velocity +EnableDraw" to draw particle velocities.
 *   3. CvdGetViewState() to see the window's data channels, solver tracks and viewport options, then the Cvd*Set tools.
 */
UCLASS(BlueprintType, MinimalAPI)
class UChaosVDViewToolset : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:

	CHAOSVDTOOLSET_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	CHAOSVDTOOLSET_API virtual void Deinitialize() override;

	/** Lists CVD settings classes and their properties with current values.
	 * Enum properties list their Options; bitmask properties list their Flags and show the value as "A|B".
	 * @param ClassFilter     Case-insensitive substring of the class name. Empty lists every class.
	 * @param PropertyFilter  Case-insensitive substring of the property name. Empty lists every property.
	 * @return JSON object: {"Classes": [{"Class", "Properties": [{"Name", "Type", "Value", "Options"?, "Flags"?,
	 *         "Members"?}]}]} or {"Error"}. Struct properties list their member names in Members. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdListSettings(const FString& ClassFilter = TEXT(""), const FString& PropertyFilter = TEXT(""));

	/** Changes a CVD setting, as editing it in the Show or Settings menu does. The setting is saved to the CVD config.
	 * @param SettingsClass  Full class name as listed by CvdListSettings, with or without the U prefix.
	 * @param Property       Property name. Struct members use dots, e.g. "ColorSettings.VelocityColor".
	 * @param Value          Enum: an option name. Bool: true or false. Bitmask: flag names joined by "|" ("None" clears),
	 *                       or "+Flag" / "-Flag" tokens to add or remove flags. Other types: Unreal text format,
	 *                       e.g. "(R=1,G=0,B=0,A=1)" for a color.
	 * @return JSON object: {"Class", "Property", "OldValue", "Value"} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdSetSetting(const FString& SettingsClass, const FString& Property, const FString& Value);

	/** Reports what the CVD window shows: data channels of its target session, solver tracks, viewport options and
	 * engine show flags.
	 * @param ShowFlagFilter  Case-insensitive substring of engine show flag names to list, e.g. "Grid". Empty lists none.
	 * @return JSON object: {"bWindowOpen", "DataChannels": [{"Name", "bEnabled"}], "SolverTracks": [{"SolverId",
	 *         "Name", "bIsServer", "bVisible"}], "Viewport"?: {"bFollowSelected", "bTranslucentSelection",
	 *         "bFrameRateOverride", "FrameRateOverride"}, "ShowFlags": [{"Name", "bEnabled"?}]}. Viewport is present while
	 *         the window is open. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdGetViewState(const FString& ShowFlagFilter = TEXT(""));

	/** Enables or disables a data channel of the session the CVD window targets (a live session or a recording
	 * client). The new state arrives asynchronously; check it with CvdGetViewState.
	 * @return JSON object: {"Channel", "bRequested"} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdSetDataChannel(const FString& Channel, bool bEnabled);

	/** Shows or hides a solver track's data in the CVD viewport, as the eye button of the track does.
	 * @return JSON object: {"SolverId", "bVisible"} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdSetSolverTrackVisible(int32 SolverId, bool bVisible);

	/** Sets an engine show flag of the CVD viewport, e.g. "Grid", "Fog", "Translucency".
	 * @return JSON object: {"Flag", "bEnabled"} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdSetShowFlag(const FString& Flag, bool bEnabled);

	/** Sets a CVD viewport option.
	 * @param Option  "FollowSelected" (keep the camera on the selected object while playing), "TranslucentSelection"
	 *                (allow clicking translucent geometry) or "FrameRateOverride" (fixed playback rate).
	 * @param Value   true or false (or 1 and 0); for FrameRateOverride also a frame rate above 1 in frames per second.
	 *                "false" plays at the recorded rate, "true" turns the override on at its current rate.
	 * @return JSON object: {"Option", "Value"} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDViewToolset")
	static CHAOSVDTOOLSET_API FString CvdSetViewportOption(const FString& Option, const FString& Value);

	//~ Begin IToolsetProvider Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider Interface

private:

	bool bToolsetRegistered = false;
};
