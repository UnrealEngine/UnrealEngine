// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "UIScalePolicy.generated.h"

class UGameViewportClient;

/**
 * How a UI subtree derives its scale relative to the game viewport's UI scale.
 *
 * The viewport applies a single scale to every widget it hosts, so a subtree that needs a different one nests its
 * own scaler and multiplies back out. These policies name a desired absolute scale; UE::UIScaling::GetScalePolicyMultiplier
 * turns that into the relative multiplier such a nested scaler needs.
 */
UENUM(BlueprintType)
enum class EUIScalePolicy : uint8
{
	/** Use the viewport's UI scale unchanged; no nested scaler is added. */
	Inherit,

	/** Never scale below 1:1 with backbuffer pixels, for layouts that become unreadable where the resolution curve dips below 1 on small viewports. */
	ClampMinToOne,

	/** Size against the physical screen so a widget covers the same real-world area on every device. Inherits where the platform cannot report a physical screen size. */
	PhysicalDensity,

	/**
	 * Fit a UUserInterfaceSettings::DesignScreenSize layout inside the viewport, so a widget covers the same fraction
	 * of the screen on every device and resolution, PIE included. Taking the smaller axis means a change of aspect ratio
	 * never enlarges the UI: wider screens gain room at the sides, narrower ones shrink it just enough to fit. Short side
	 * is matched to short side, so the same design size serves portrait and rotating leaves widget size unchanged.
	 */
	ScreenFraction,
};

namespace UE::UIScaling
{
	/**
	 * Multiplier a subtree applies on top of the viewport's UI scale to reach the scale its policy asks for.
	 *
	 * Returns 1 - meaning inherit, and no nested scaler is needed - for EUIScalePolicy::Inherit, when the viewport is
	 * unavailable, whenever the policy's inputs cannot be resolved on the current platform, and for any policy the
	 * implementation does not handle, so a newly added one defaults to leaving the scale alone rather than guessing.
	 */
	ENGINE_API float GetScalePolicyMultiplier(EUIScalePolicy Policy, const UGameViewportClient* ViewportClient);
}
