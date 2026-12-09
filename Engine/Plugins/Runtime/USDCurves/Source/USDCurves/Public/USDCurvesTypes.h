// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Curves/RealCurve.h"
#include "Curves/RichCurve.h"
#include "Misc/FrameRate.h"
#include "Misc/Optional.h"
#include "Misc/Timecode.h"
#include "UObject/NameTypes.h"

namespace UE::USDCurves
{
	/** One key of a numeric curve, in seconds. */
	struct FCurveKey
	{
		/** Seconds; the key's tick is SecondsToTick(Time). */
		double Time = 0.0;
		double Value = 0.0;
		ERichCurveInterpMode InterpMode = RCIM_Cubic;
		ERichCurveTangentMode TangentMode = RCTM_Auto;
		ERichCurveTangentWeightMode WeightMode = RCTWM_WeightedNone;
		/** Value per second. */
		double ArriveTangent = 0.0;
		double LeaveTangent = 0.0;
		/** Handle length in (seconds, value). */
		double ArriveWeight = 0.0;
		double LeaveWeight = 0.0;

		/** Every field compared exactly: a Float curve read back holds its tangents unrounded, so they can differ from the original's floats. */
		USDCURVES_API bool operator==(const FCurveKey& Other) const;
	};

	/** A curve's timecode: the source's timecode, unchanged, and the time it labels. */
	struct FCurveTimecode
	{
		FTimecode Timecode;
		FFrameRate Rate;
		/** The time the timecode labels. */
		double Seconds = 0.0;
		/** The take's slate name; empty for none. */
		FString Slate;

		USDCURVES_API bool operator==(const FCurveTimecode& Other) const;
	};

	enum class ECurveValueType : uint8
	{
		Float,
		Double,
	};

	/** A numeric curve, written as a Bezier spline. */
	struct FCurve
	{
		FString Name;
		ECurveValueType ValueType = ECurveValueType::Float;
		/** In time order. */
		TArray<FCurveKey> Keys;
		ERichCurveExtrapolation PreInfinity = RCCE_Constant;
		ERichCurveExtrapolation PostInfinity = RCCE_Constant;
		TOptional<double> DefaultValue;
		TOptional<FCurveTimecode> Timecode;

		USDCURVES_API bool operator==(const FCurve& Other) const;
	};

	enum class EDiscreteValueType : uint8
	{
		Bool,
		Int,
		Int64,
		Enum,
		Name,
		String,
	};

	/** A bool, int, int64, enum, name or string curve, written as held time samples. */
	struct FDiscreteCurve
	{
		FString Name;
		EDiscreteValueType ValueType = EDiscreteValueType::Int;
		/** Seconds, in time order. */
		TArray<double> Times;
		/** One value per time, in the array of the curve's type; Int and Enum curves use IntValues, Int64 curves Int64Values. */
		TArray<bool> BoolValues;
		TArray<int32> IntValues;
		TArray<int64> Int64Values;
		TArray<FName> NameValues;
		TArray<FString> StringValues;
		/** The default, in the member of the curve's type. */
		bool bHasDefaultValue = false;
		bool BoolDefault = false;
		int32 IntDefault = 0;
		int64 Int64Default = 0;
		FName NameDefault;
		FString StringDefault;
		ERichCurveExtrapolation PreInfinity = RCCE_Constant;
		ERichCurveExtrapolation PostInfinity = RCCE_Constant;
		/** Enum curves: the enum's path, for example /Script/Engine.ERichCurveInterpMode. */
		FString EnumPath;
		bool bUseDefaultValueBeforeFirstKey = false;
		TOptional<FCurveTimecode> Timecode;

		/** Compares every field, including the arrays and default of the value types the curve isn't. */
		USDCURVES_API bool operator==(const FDiscreteCurve& Other) const;
	};

	/** The file's time base, as WriteTimeHeader writes it: seconds = (time code - TimeCodeAtSecondZero) / TimeCodesPerSecond. */
	struct FTimeMapping
	{
		double TimeCodesPerSecond = 24.0;
		double TimeCodeAtSecondZero = 0.0;
		/** Key times are whole ticks at this rate. */
		FFrameRate TickResolution = FFrameRate(24000, 1);
		/** The rate the curves are shown at. */
		FFrameRate DisplayRate = FFrameRate(30, 1);
	};

	/** How the caller's curves evaluate. */
	struct FShapeRules
	{
		/** A Linear key followed by a Cubic key draws a curve. */
		bool bLinearToCubicIsCurve = false;
		/** Overlapping weighted handles are shortened in proportion. */
		bool bAvoidOverlappingWeightedTangents = false;
		/** Linear extrapolation follows the edge key; otherwise it takes the slope through the two edge keys. */
		bool bLinearExtrapolationFromEdgeKey = false;
		/** A key with None interpolation holds its value; otherwise it evaluates as Cubic. */
		bool bNoneInterpolationIsHeld = false;

		/** The rules FRichCurve evaluates by. */
		USDCURVES_API static FShapeRules RichCurve();
	};
}
