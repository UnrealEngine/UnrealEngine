// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputModifiers.h"
#include "Math/IntPoint.h"
#include "Misc/Optional.h"

#include "InputModifierScreenSpaceMousePosition.generated.h"

class APlayerController;

/**
 * Input modifier that replaces the raw input value with the pointer position in screen-space centimeters,
 * as a Verse vector3 {Forward=0, Left=+x_cm, Up=-y_cm} measured from the top-left, Up negated so that it increases
 * toward the top of the screen.
 *
 * Attach this modifier to an input action to receive the cursor position directly
 * as the action value instead of a delta.
 *
 * This is useful for feeding absolute cursor position into Verse viewport
 * projection/deprojection APIs, which also operate in screen-space centimeters.
 *
 * When a frame has no valid sample the last position it resolved is reused, or zero when there is none or it now falls
 * outside the viewport. A zero input value passes through untouched and clears that cache.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "(Verse Input) Screen Space Mouse Position"))
class UInputModifierScreenSpaceMousePosition final : public UInputModifier
{
	GENERATED_BODY()

protected:
	virtual FInputActionValue ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override;

	virtual void ReceiveModifierReinstanced_Implementation(const UInputModifier* OldModifier) override;

	/**
	 * Returns the Scene Graph UI DPI scale for the given player controller's viewport,
	 * or 1.0 if the controller is null.
	 *
	 * Mirrors verse::player::GetViewportDPIScale, but works directly from a PlayerController
	 * so the modifier can run before the verse::player is registered (e.g. during early input
	 * eval at level start, when GetPlayerForController may still return null).
	 */
	static float GetViewportDPIScale(const APlayerController* PC);

private:
	/** True when Position lies within the viewport extents. */
	static bool IsPositionWithinViewport(const FIntPoint& Position, const FIntPoint& ViewportSize);

	/** Last position resolved by this modifier. */
	TOptional<FIntPoint> LastValidPixelPos;
};
