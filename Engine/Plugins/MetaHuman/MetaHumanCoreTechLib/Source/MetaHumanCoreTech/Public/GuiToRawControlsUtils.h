// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"

namespace GuiToRawControlsUtils
{
	/**
	 * Convert the solver's gui controls (e.g. "CTRL_L_mouth_thicknessD.ty") to the rig's raw controls
	 * (e.g. "CTRL_expressions_mouthLipsThinInwardDL"). Gui controls missing from the input take their default value.
	 * Gui values outside the control's range saturate at the range limit.
	 *
	 * Most gui controls are "split": the positive half of the control drives one raw control and the negative half
	 * drives another, so at most one of the pair is non-zero for any gui value.
	 */
	METAHUMANCORETECH_API TMap<FString, float> ConvertGuiToRawControls(const TMap<FString, float>& InGuiControls);

	/**
	 * Convert raw controls back to gui controls. This is the inverse of ConvertGuiToRawControls and is intended for raw
	 * controls that may have been modified after conversion, e.g. smoothed, so that the raw controls no longer
	 * correspond exactly to a single set of gui controls.
	 *
	 * Raw controls missing from the input are treated as zero. Raw controls that are not part of the rig are ignored.
	 * The result is always a complete set of gui controls, each within its range.
	 *
	 * For a split control the value is the net of its two halves (positive half minus negative half). This is what the
	 * original signed value is when the two halves have been modified linearly and independently, e.g. smoothed.
	 * For the few controls that blend several raw controls (e.g. the multi-phase "sticky" and "swallow" controls) the
	 * value is the least-squares best fit to the raw controls.
	 *
	 * When the input is exactly the output of ConvertGuiToRawControls, converting the result back to raw controls
	 * reproduces the input.
	 */
	METAHUMANCORETECH_API TMap<FString, float> ConvertRawToGuiControls(const TMap<FString, float>& InRawControls);

	/**
	 * Make raw controls consistent with the rig by converting them to gui controls and back. Raw controls that have
	 * been modified independently of each other, e.g. smoothed, can leave both halves of a split control non-zero at
	 * the same time or push a value outside its range. The rig, and anything that converts raw controls back to gui
	 * controls (e.g. the offline animation filter), cannot represent that. After projection each split control has at
	 * most one non-zero half and every value is within its range.
	 *
	 * The returned map has exactly the same keys as the input. Keys that are not rig raw controls are returned
	 * unchanged. Raw controls that are missing from the input are not added, but are treated as zero when projecting.
	 * Input that is already consistent is returned unchanged (to floating point precision).
	 */
	METAHUMANCORETECH_API TMap<FString, float> ProjectRawControlsOntoRig(const TMap<FString, float>& InRawControls);
}
