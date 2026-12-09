// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

struct FCharacterEditViewportProfile;
struct FCharacterViewportDebugSettings;
struct FEngineShowFlagsSetting;
struct FPostProcessSettings;

/** Viewport operations supplied by the host. */
class ICharacterViewportProfileController
{
public:
	virtual ~ICharacterViewportProfileController() = default;

	/**
	 * Apply overrides to editor and game defaults, preserving view-mode and game-view constraints.
	 * Apply post processing, screen percentage, and overridden light transmission.
	 * Refresh transmission when preview lights load; leave lights unchanged without an override.
	 */
	virtual void ApplyViewportProfile(const FCharacterEditViewportProfile& InProfile) = 0;

	/** Apply only show flags, preserving post processing and all other viewport settings. */
	virtual void ApplyShowFlagOverrides(const TArray<FEngineShowFlagsSetting>& InSettings) = 0;

	/** Rebuild both flag banks from host defaults and overrides; return whether rendered flags changed. */
	virtual bool ResetShowFlagOverrides(const TArray<FEngineShowFlagsSetting>& InSettings) = 0;

	/** Query the active viewport bank after native constraints have been applied. */
	virtual bool TryGetEffectiveShowFlag(const FString& InShowFlagName, bool& bOutEnabled) const = 0;

	/** Native toolbar toggle callback used to mirror user changes into transient tool state. */
	virtual void SetShowFlagOverrideChangedCallback(TFunction<void(const FString&, bool)> InCallback) = 0;

	/** Apply transient debug overrides without changing viewport profile settings. */
	virtual void ApplyDebugSettings(const FCharacterViewportDebugSettings& InSettings) = 0;

	/** Restore the viewport's prior debug overrides. */
	virtual void RestoreDebugSettings() = 0;

	/** Does this named target currently have a skeletal mesh available for debug drawing? */
	virtual bool IsDebugPartAvailable(FName InPart) const = 0;

	/** Does the global Bones show flag currently override selective bone drawing? */
	virtual bool AreGlobalBonesEnabled() const = 0;

	/** Does the viewport differ from the profile and streaming boost? */
	virtual bool HasViewportProfileChanges(const FCharacterEditViewportProfile& InProfile, int32 InTextureStreamingBoost) const = 0;

	/** Change post processing only; preserve other viewport edits. */
	virtual void SetPostProcessSettings(const FPostProcessSettings& InSettings) = 0;

	/** Set this viewport's streaming boost, not a global CVar. */
	virtual void SetTextureStreamingBoost(int32 InBoost) = 0;

	/** Restore viewport settings and streaming boost, but not lights. */
	virtual void RestoreViewportSettings() = 0;
};
