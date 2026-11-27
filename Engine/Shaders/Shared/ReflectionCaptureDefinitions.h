// Copyright Epic Games, Inc. All Rights Reserved.

/*================================================================================================
	ReflectionCaptureDefinitions.h: Used in shaders and C++ code to define common constants
	!!! Changing this file requires recompilation of the engine !!!
=================================================================================================*/
#pragma once

// Number of float4 used to store a single capture in the mobile reflection capture uniform block (see FMobileReflectionCaptureShaderData):
// PositionHighAndRadius, PositionLow, CaptureProperties, CaptureOffsetAndAverageBrightness, InverseTransform (4 rows), CaptureScales, CaptureCullDistanceParams.
#define MOBILE_REFLECTION_CAPTURE_FLOAT4_STRIDE 10

#define MOBILE_MAX_NUM_REFLECTION_CAPTURES 100
#define MOBILE_REFLECTION_CAPTURE_FLOAT4_COUNT (MOBILE_MAX_NUM_REFLECTION_CAPTURES * MOBILE_REFLECTION_CAPTURE_FLOAT4_STRIDE)
