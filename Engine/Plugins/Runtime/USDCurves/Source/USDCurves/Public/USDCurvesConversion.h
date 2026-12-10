// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/FrameNumber.h"
#include "USDCurvesTypes.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/ts/spline.h"
#include "pxr/base/vt/dictionary.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/types.h"
#include "pxr/usd/sdf/valueTypeName.h"
#include "pxr/usd/usd/attribute.h"
#include "USDIncludesEnd.h"
#endif // USE_USD_SDK

namespace UE::USDCurves
{
	/** A key's tick: its seconds at the mapping's tick resolution, rounded to a whole tick and clamped to FFrameNumber's range. */
	[[nodiscard]] USDCURVES_API FFrameNumber SecondsToTick(double Seconds, const FTimeMapping& Time);

	/** A tick's seconds: the closest double. */
	[[nodiscard]] USDCURVES_API double TickToSeconds(FFrameNumber Tick, const FTimeMapping& Time);

#if USE_USD_SDK
	/** What one curve attribute holds. Create, copy and destroy it inside an FScopedUsdAllocs scope. */
	struct FCurveAttributeData
	{
		pxr::SdfValueTypeName ValueType;
		/** Empty when the curve has no default. */
		pxr::VtValue DefaultValue;
		/** Numeric curves. */
		pxr::TsSpline Spline;
		/** Discrete curves, and numeric curves another tool wrote as samples. */
		pxr::SdfTimeSampleMap TimeSamples;
		/** The stage interpolates time samples held. */
		bool bHeldTimeSamples = false;
		/** The curve keys, under "curve"; merged into the attribute's custom data. */
		pxr::VtDictionary CustomData;
	};

	/**
	 * A numeric curve as a Bezier spline, with the curve keys it needs to come back identically. Knot times are the keys' whole ticks, and
	 * curve:seconds holds their seconds. Of the keys at one tick only the last is kept; the others are counted in OutNumSkippedKeys. Call inside
	 * an FScopedUsdAllocs scope.
	 */
	[[nodiscard]] USDCURVES_API FCurveAttributeData CurveToUsd(const FCurve& Curve, const FTimeMapping& Time, const FShapeRules& Rules, int32* OutNumSkippedKeys = nullptr);

	/**
	 * Reads a numeric curve; false with OutError when the data can't be read as one. A Float curve's values and weights come back rounded to
	 * float, and its tangents unrounded. A key's seconds come from curve:seconds, or from its time code when another tool moved or added it. A
	 * curve the plugin wrote whose spline another tool replaced with time samples reads them as that tool's keys, with the curve's name and
	 * timecode, and a blocked time sample is rejected. Call inside an FScopedUsdAllocs scope.
	 */
	USDCURVES_API bool UsdToCurve(const FCurveAttributeData& Data, const FTimeMapping& Time, FCurve& OutCurve, FString& OutError);

	/**
	 * A bool, int, int64, enum, name or string curve as held time samples at the keys' whole ticks, with its curve keys. Of the keys at one tick
	 * only the last is kept. Call inside an FScopedUsdAllocs scope.
	 */
	[[nodiscard]] USDCURVES_API FCurveAttributeData DiscreteCurveToUsd(const FDiscreteCurve& Curve, const FTimeMapping& Time);

	/** Reads a discrete curve; false with OutError when the data can't be read as one, as with a blocked time sample. Call inside an FScopedUsdAllocs scope. */
	USDCURVES_API bool UsdToDiscreteCurve(const FCurveAttributeData& Data, const FTimeMapping& Time, FDiscreteCurve& OutCurve, FString& OutError);

	/**
	 * Reads what a curve attribute holds, resolved through its stage, value clips included; its default is an authored one, never a schema's
	 * fallback, and its curve keys are those of the strongest layer that has them, without curve:version when a stronger layer holds values
	 * another tool wrote over the curve. A blocked time sample is kept as an SdfValueBlock. Call inside an FScopedUsdAllocs scope.
	 */
	USDCURVES_API FCurveAttributeData ReadCurveAttribute(const pxr::UsdAttribute& Attribute);

	/**
	 * Authors the data on the attribute: clears its default, time samples and spline at the edit target, then writes the data's default, its
	 * spline (when it has knots) or else its time samples, and its "curve" custom data (cleared when the data has none), leaving the attribute's
	 * other custom data alone. With no default, it writes a blocked default when another layer's default, spline or samples would show through.
	 * Nothing is written when the data's value type isn't the attribute's. Call inside an FScopedUsdAllocs scope.
	 */
	USDCURVES_API void WriteCurveAttribute(const pxr::UsdAttribute& Attribute, const FCurveAttributeData& Data);

	/**
	 * Checks a curve attribute: its value type, curve:version, the curve keys and their value types and tokens, the enum path, the timecode, and
	 * spline features Unreal curves can't hold. Every message starts with the attribute's path. Call inside an FScopedUsdAllocs scope.
	 */
	USDCURVES_API void ValidateCurveAttribute(const pxr::UsdAttribute& Attribute, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);

	/**
	 * Writes the time mapping into the layer: timeCodesPerSecond, framesPerSecond (the display rate), and in its custom layer data the tick
	 * resolution and display rate as "Numerator/Denominator" and TimeCodeAtSecondZero. Call inside an FScopedUsdAllocs scope.
	 */
	USDCURVES_API void WriteTimeHeader(const pxr::SdfLayerHandle& Layer, const FTimeMapping& Time);

	/**
	 * Reads the time mapping WriteTimeHeader wrote; false with OutError, leaving OutTime alone, when the layer has no time header or a malformed
	 * one. Call inside an FScopedUsdAllocs scope.
	 */
	USDCURVES_API bool ReadTimeHeader(const pxr::SdfLayerHandle& Layer, FTimeMapping& OutTime, FString& OutError);
#endif // USE_USD_SDK
}
