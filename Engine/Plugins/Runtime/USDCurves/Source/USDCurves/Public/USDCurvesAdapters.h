// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Curves/IntegralCurve.h"
#include "Curves/NameCurve.h"
#include "Curves/RichCurve.h"
#include "Curves/SimpleCurve.h"
#include "Curves/StringCurve.h"
#include "USDCurvesTypes.h"

/** Engine curves to and from the plugin's curves. Float times and values widen to double exactly and narrow back exactly. */
namespace UE::USDCurves
{
	/** An FRichCurve as a Float curve; its MAX_flt default means no default. */
	USDCURVES_API FCurve FromRichCurve(const FRichCurve& Curve, const FString& Name);

	/**
	 * Replaces an FRichCurve's keys, key handles, extrapolation and default; tangents are kept as they are, not recomputed. Times narrow to
	 * float; a key that narrows onto the previous key's time takes the next float, so close keys stay apart and in order. The other To
	 * functions narrow times the same way.
	 */
	USDCURVES_API void ToRichCurve(const FCurve& Curve, FRichCurve& OutCurve);

	/** An FSimpleCurve as a Float curve: every key takes tangent mode User, and Constant when the curve is Constant, else Linear, as it evaluates. */
	USDCURVES_API FCurve FromSimpleCurve(const FSimpleCurve& Curve, const FString& Name);

	/** Replaces an FSimpleCurve's keys and key handles; its interpolation is the first key's, Linear for Cubic or no keys. */
	USDCURVES_API void ToSimpleCurve(const FCurve& Curve, FSimpleCurve& OutCurve);

	/** An FIntegralCurve as an Int curve; its MAX_int32 default means no default. */
	USDCURVES_API FDiscreteCurve FromIntegralCurve(const FIntegralCurve& Curve, const FString& Name);

	/** Replaces an FIntegralCurve's keys and default. Handles of its old keys stay mapped; delete those keys first to drop them. */
	USDCURVES_API void ToIntegralCurve(const FDiscreteCurve& Curve, FIntegralCurve& OutCurve);

	/** An FNameCurve as a Name curve, with no default. */
	USDCURVES_API FDiscreteCurve FromNameCurve(const FNameCurve& Curve, const FString& Name);

	/** Replaces an FNameCurve's keys. Handles of its old keys stay mapped; delete those keys first to drop them. */
	USDCURVES_API void ToNameCurve(const FDiscreteCurve& Curve, FNameCurve& OutCurve);

	/** An FStringCurve as a String curve that uses its default before the first key, as FStringCurve does; its empty default means no default. */
	USDCURVES_API FDiscreteCurve FromStringCurve(const FStringCurve& Curve, const FString& Name);

	/**
	 * Replaces an FStringCurve's keys and default; without bUseDefaultValueBeforeFirstKey, the default is the first key's value, as USD holds the
	 * first sample before it. Handles of its old keys stay mapped; delete those keys first to drop them.
	 */
	USDCURVES_API void ToStringCurve(const FDiscreteCurve& Curve, FStringCurve& OutCurve);
}
