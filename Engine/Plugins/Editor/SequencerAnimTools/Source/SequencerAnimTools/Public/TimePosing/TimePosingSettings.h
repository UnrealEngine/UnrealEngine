// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "TimePosing/TimePosingTypes.h"

#include "TimePosingSettings.generated.h"

/**
 * Per-project user settings for the Time Posing tool. Editable under
 * Editor Preferences > Plugins > Time Posing (or via the Settings menu).
 *
 * The widths control how the four anchors are seeded the first time Time Posing is
 * created for a Sequencer. Once seeded, the anchors persist and the user's manual
 * adjustments are preserved across toggles - the widths are not re-applied.
 *
 * bCenterOnCurrentFrame is consulted live every time the Sequencer's global time
 * changes, not just at seed time - flipping the flag at runtime takes effect on the
 * next time change broadcast.
 */
UCLASS(config=EditorPerProjectUserSettings, MinimalAPI, meta=(DisplayName="Time Posing"))
class UTimePosingSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/**
	 * Seconds spanned by the central full-weight band - the distance from MiddleLeft to
	 * MiddleRight when the tool is first seeded. Only used on the first seed; user drags
	 * after that determine the live width.
	 *
	 * Zero is a valid value and is the default - it seeds MiddleLeft == MiddleRight so the
	 * full-weight band is a single frame at the playhead. Drag a middle anchor outward to
	 * widen the band.
	 */
	UPROPERTY(config, EditAnywhere, Category="Time Posing", meta=(ClampMin="0.0", UIMin="0.0"))
	double TimePoseCenterWidth = 0.0;

	/**
	 * Seconds spanned by each falloff band - the distance from FarLeft to MiddleLeft, and
	 * from MiddleRight to FarRight, when the tool is first seeded. Only used on the first
	 * seed.
	 */
	UPROPERTY(config, EditAnywhere, Category="Time Posing", meta=(ClampMin="0.01", UIMin="0.01"))
	double TimePoseFalloffWidth = 0.5;

	/**
	 * Default falloff applied to both sides on the first seed. Subsequent changes to this
	 * setting do not retro-apply to already-seeded extensions.
	 */
	UPROPERTY(config, EditAnywhere, Category="Time Posing")
	ETimePosingFalloff Falloff = ETimePosingFalloff::EaseIn;

	/**
	 * When true, the four anchors slide along with the Sequencer's current time as it
	 * changes, preserving the relative offsets between them. When false the anchors stay
	 * where the user placed them.
	 */
	UPROPERTY(config, EditAnywhere, Category="Time Posing")
	bool bCenterOnCurrentFrame = true;
};
