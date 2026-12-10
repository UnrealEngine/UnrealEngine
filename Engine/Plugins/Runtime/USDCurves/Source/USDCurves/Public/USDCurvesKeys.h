// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/** The custom data keys of a curve attribute, of its knots and of a layer's time header, as key paths. */
namespace UE::USDCurves::Keys
{
	/** The custom data dictionary every key is in. */
	inline constexpr const char* Scope = "curve";

	/** The version this plugin writes. */
	inline constexpr int32 CurrentVersion = 1;

	// Attribute keys
	inline constexpr const char* Version = "curve:version";
	inline constexpr const char* Name = "curve:name";
	inline constexpr const char* DefaultTangentMode = "curve:defaultTangentMode";
	inline constexpr const char* PreInfinity = "curve:preInfinity";
	inline constexpr const char* PostInfinity = "curve:postInfinity";
	inline constexpr const char* Enum = "curve:enum";
	inline constexpr const char* UseDefaultValueBeforeFirstKey = "curve:useDefaultValueBeforeFirstKey";
	inline constexpr const char* Timecode = "curve:timecode";
	inline constexpr const char* TimecodeRate = "curve:timecodeRate";
	inline constexpr const char* TimecodeTime = "curve:timecodeTime";
	inline constexpr const char* Slate = "curve:slate";
	inline constexpr const char* Seconds = "curve:seconds";

	// Layer keys, in the layer's custom data
	inline constexpr const char* TickResolution = "curve:tickResolution";
	inline constexpr const char* DisplayRate = "curve:displayRate";
	inline constexpr const char* TimeCodeAtSecondZero = "curve:timeCodeAtSecondZero";

	// Knot keys
	inline constexpr const char* TangentMode = "curve:tangentMode";
	inline constexpr const char* WeightMode = "curve:weightMode";
	inline constexpr const char* InterpMode = "curve:interpMode";
	inline constexpr const char* ArriveWeight = "curve:arriveWeight";
	inline constexpr const char* LeaveWeight = "curve:leaveWeight";
	inline constexpr const char* ArriveTangent = "curve:arriveTangent";
	inline constexpr const char* LeaveTangent = "curve:leaveTangent";
}
