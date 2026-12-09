// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "USDCurvesTypes.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/spline.h"
#include "pxr/base/vt/dictionary.h"
#include "USDIncludesEnd.h"

#include <string>

/** Helpers the conversions, the attribute functions and the validator share. Call inside an FScopedUsdAllocs scope. */
namespace UE::USDCurves::Internal
{
	/** The string at a key path, or nullptr. */
	const char* GetString(const pxr::VtDictionary& Dictionary, const char* KeyPath);

	/** The number (double, float or int) at a key path, as a double. */
	TOptional<double> GetNumber(const pxr::VtDictionary& Dictionary, const char* KeyPath);

	/** Sets a string at a key path; nothing for a null value. */
	void SetString(pxr::VtDictionary& Dictionary, const char* KeyPath, const char* Value);
	void SetKnotString(pxr::TsKnot& Knot, const char* KeyPath, const char* Value);

	std::string ToStdString(const FString& Text);
	FString ToFString(const std::string& Text);

	/** The data's curve:version, unset for data another tool wrote. */
	TOptional<int32> GetVersion(const pxr::VtDictionary& CustomData);

	/** Writes curve:version, curve:name, the extrapolation keys that aren't Constant and the timecode keys. */
	void WriteCommonKeys(pxr::VtDictionary& CustomData, const FString& Name, ERichCurveExtrapolation PreInfinity, ERichCurveExtrapolation PostInfinity,
		const TOptional<FCurveTimecode>& Timecode, const FTimeMapping& Mapping);

	/**
	 * What a spline has that Unreal curves can't hold (a value block, a dual-valued knot or an AutoEase knot), or empty. On a curve the plugin
	 * wrote, a side's extrapolation isn't checked when the custom data holds that side's infinity key.
	 */
	FString FindUnsupportedSplineFeature(const pxr::TsSpline& Spline, const pxr::VtDictionary& CustomData);

	/**
	 * Reads curve:name, the extrapolation keys (left alone when absent) and the timecode keys (unset unless the timecode, its rate and its time
	 * read). The extrapolation keys win over a spline's extrapolation, which .usdc rewrites for loops (design, 5.8).
	 */
	void ReadCommonKeys(const pxr::VtDictionary& CustomData, const FTimeMapping& Mapping, FString& OutName, ERichCurveExtrapolation& InOutPreInfinity,
		ERichCurveExtrapolation& InOutPostInfinity, TOptional<FCurveTimecode>& OutTimecode);

	/** Writes curve:seconds: each key's seconds, in time order; nothing for no keys. */
	void WriteSeconds(pxr::VtDictionary& CustomData, const TArray<double>& Seconds);

	/** The seconds in curve:seconds, by the whole tick each rounds to. */
	TMap<double, double> ReadSeconds(const pxr::VtDictionary& CustomData, const FTimeMapping& Mapping);

	/** A key's seconds: those stored for its tick, else its time code's. A key another tool moved within its tick keeps the stored seconds. */
	double KeySeconds(double TimeCode, const TMap<double, double>& StoredSeconds, const FTimeMapping& Mapping);
}
#endif // USE_USD_SDK
