// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

class UCurveFloat;
struct FAudioToolkitValueControlBehaviorSettings;
struct FPropertyChangedEvent;

// Helpers for UMG widgets embedding the value-control Behavior block.
namespace UE::Audio::WidgetToolkit::UMGBehaviorHelpers
{
	// Resolves the Behavior block's custom mapping curve; null outside Custom mapping or with no curve set. The load
	// itself runs only when the path changes; a failed load falls back to find-only probes so a broken path does not
	// trigger a synchronous load attempt on every sync.
	// Call it each sync with the curve it last returned and a path the widget keeps; keep the result for the next call.
	UE_API const UCurveFloat* ResolveMappingCurve(const FAudioToolkitValueControlBehaviorSettings& InBehavior, const UCurveFloat* InLoadedCurve, FSoftObjectPath& InOutAttemptedPath);

	// Adapts a curve into a Slate-side mapping function holding it weakly; unset for a null curve.
	UE_API TFunction<float(float)> MakeMappingFunction(const UCurveFloat* InCurve);

#if WITH_EDITOR
	// When the edit changed the Behavior block's Mapping or reset its Units Text, sets its units to the mapping's ("dB",
	// "Hz", or none); the units stay editable afterwards.
	UE_API void ApplyMappingUnitsOnEdit(const FPropertyChangedEvent& InPropertyChangedEvent, FAudioToolkitValueControlBehaviorSettings& InOutBehavior);
#endif
}

#undef UE_API
