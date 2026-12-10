// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 * Steering tables of the upmixer.
 *
 * They describe how a frequency bin of the stereo input is distributed to the output channels, depending on the level
 * ratio of the two input channels and the phase offset between them.
 *
 * Each row belongs to a phase offset (the left channel leading or lagging by that many degrees), each column to an
 * output channel in the order FL, FR, C, SL, SR, BL, BR. The values are gains in dB relative to the amplitude of
 * the louder input channel, which is regarded as the left one. If the right one is louder, left and right are
 * mirrored. -100 dB means silence.
 *
 * The "full" tables are for input channels of the same level (ratio 1). The "half" tables are for a level ratio of
 * 0.5. Other ratios are interpolated, and ratios below 0.5 are interpolated toward a signal that only
 * is in the front left channel.
 */
namespace AudioUpmixer
{
	constexpr int32 NumSteeringChannels = 7;

	constexpr int32 NumFullPhaseKnots = 13;
	constexpr float FullPhaseStepDegrees = 15.0f;

	constexpr int32 NumHalfPhaseKnots = 5;
	constexpr float HalfPhaseStepDegrees = 45.0f;

	/** 5.1, level ratio 1, phase offsets 0 to 180 degrees in steps of 15. */
	constexpr float SteeringFull51[NumFullPhaseKnots][NumSteeringChannels] =
	{
		{  -25.6f,  -25.6f,    2.4f, -100.0f, -100.0f, -100.0f, -100.0f },  // 0
		{   -7.1f,   -7.1f,   -4.7f,  -31.1f,  -31.1f, -100.0f, -100.0f },  // 15
		{   -6.0f,   -6.0f,   -7.8f,  -19.4f,  -19.4f, -100.0f, -100.0f },  // 30
		{   -6.2f,   -6.2f,   -9.6f,  -14.7f,  -14.7f, -100.0f, -100.0f },  // 45
		{   -6.7f,   -6.7f,  -10.9f,  -12.0f,  -12.0f, -100.0f, -100.0f },  // 60
		{   -7.5f,   -7.5f,  -12.0f,  -10.4f,  -10.4f, -100.0f, -100.0f },  // 75
		{   -8.6f,   -8.6f,  -13.0f,   -8.9f,   -8.9f, -100.0f, -100.0f },  // 90
		{   -9.6f,   -9.6f,  -14.0f,   -7.5f,   -7.5f, -100.0f, -100.0f },  // 105
		{   -9.6f,   -9.6f,  -19.5f,   -6.2f,   -6.2f, -100.0f, -100.0f },  // 120
		{  -10.0f,  -10.0f,  -37.2f,   -4.9f,   -4.9f, -100.0f, -100.0f },  // 135
		{  -12.4f,  -12.4f, -100.0f,   -3.4f,   -3.4f, -100.0f, -100.0f },  // 150
		{  -20.0f,  -20.0f, -100.0f,   -2.0f,   -2.0f, -100.0f, -100.0f },  // 165
		{ -100.0f, -100.0f, -100.0f,    0.0f,   -0.0f, -100.0f, -100.0f },  // 180
	};

	/** 5.1, level ratio 0.5, phase offsets 0 to 180 degrees in steps of 45. */
	constexpr float SteeringHalf51[NumHalfPhaseKnots][NumSteeringChannels] =
	{
		{   -5.9f,  -41.9f,   -3.3f,  -50.1f, -100.0f, -100.0f, -100.0f },  // 0
		{   -6.1f,  -13.2f,  -10.6f,  -11.1f,  -41.3f, -100.0f, -100.0f },  // 45
		{   -6.7f,  -21.3f,  -11.9f,   -6.5f,  -27.8f, -100.0f, -100.0f },  // 90
		{   -3.2f, -100.0f, -100.0f,   -1.1f, -100.0f, -100.0f, -100.0f },  // 135
		{  -22.3f, -100.0f,  -84.1f,    0.9f, -100.0f, -100.0f, -100.0f },  // 180
	};

	/** 7.1, level ratio 1, phase offsets 0 to 180 degrees in steps of 15. */
	constexpr float SteeringFull71[NumFullPhaseKnots][NumSteeringChannels] =
	{
		{  -25.6f,  -25.6f,    2.4f, -100.0f, -100.0f, -100.0f, -100.0f },  // 0
		{   -7.7f,   -7.7f,   -4.7f,  -28.1f,  -28.1f, -100.0f, -100.0f },  // 15
		{   -8.1f,   -8.1f,   -7.8f,  -16.4f,  -16.4f,  -66.1f,  -66.1f },  // 30
		{   -9.8f,   -9.8f,   -9.6f,  -12.5f,  -12.5f,  -35.0f,  -35.0f },  // 45
		{  -11.1f,  -11.1f,  -10.9f,  -11.7f,  -11.7f,  -23.6f,  -23.6f },  // 60
		{  -12.2f,  -12.2f,  -12.0f,  -12.2f,  -12.2f,  -17.8f,  -17.8f },  // 75
		{  -13.2f,  -13.2f,  -13.0f,  -13.2f,  -13.2f,  -13.8f,  -13.8f },  // 90
		{  -14.2f,  -14.2f,  -14.0f,  -14.2f,  -14.2f,  -10.9f,  -10.9f },  // 105
		{  -14.4f,  -14.4f,  -19.5f,  -13.9f,  -13.9f,   -9.2f,   -9.2f },  // 120
		{  -16.4f,  -16.4f,  -37.2f,  -12.6f,  -12.6f,   -7.9f,   -7.9f },  // 135
		{  -25.1f,  -25.1f, -100.0f,  -11.7f,  -11.7f,   -6.2f,   -6.2f },  // 150
		{  -74.3f,  -74.3f, -100.0f,  -17.0f,  -17.0f,   -3.2f,   -3.2f },  // 165
		{ -100.0f, -100.0f, -100.0f, -100.0f, -100.0f,    0.0f,   -0.0f },  // 180
	};

	/** 7.1, level ratio 0.5, phase offsets 0 to 180 degrees in steps of 45. */
	constexpr float SteeringHalf71[NumHalfPhaseKnots][NumSteeringChannels] =
	{
		{   -6.0f,  -41.9f,   -3.3f,  -47.2f, -100.0f,  -84.1f, -100.0f },  // 0
		{  -10.5f,  -13.5f,  -10.6f,  -11.1f,  -38.3f,  -22.0f, -100.0f },  // 45
		{  -11.4f,  -21.3f,  -11.9f,  -11.4f, -100.0f,  -10.9f,  -27.8f },  // 90
		{ -100.0f, -100.0f, -100.0f,   -0.2f, -100.0f,  -14.5f, -100.0f },  // 135
		{ -100.0f, -100.0f,  -84.1f,  -19.3f, -100.0f,    0.3f, -100.0f },  // 180
	};
}
