// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

struct FCharacterEditViewportProfile;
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

	/** Does the viewport differ from the profile and streaming boost? */
	virtual bool HasViewportProfileChanges(const FCharacterEditViewportProfile& InProfile, int32 InTextureStreamingBoost) const = 0;

	/** Change post processing only; preserve other viewport edits. */
	virtual void SetPostProcessSettings(const FPostProcessSettings& InSettings) = 0;

	/** Set this viewport's streaming boost, not a global CVar. */
	virtual void SetTextureStreamingBoost(int32 InBoost) = 0;

	/** Restore viewport settings and streaming boost, but not lights. */
	virtual void RestoreViewportSettings() = 0;
};
