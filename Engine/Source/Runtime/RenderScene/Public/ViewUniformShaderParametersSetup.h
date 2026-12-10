// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DebugViewShaderMode.h"

class FViewUniformShaderParameters;
struct FViewMatrices;

struct FSetupViewUniformParametersInputs
{
	FIntRect UnscaledViewRect;
	double WorldTimeSeconds                  = 0.0;
	double RealTimeSeconds                   = 0.0;
	float DeltaWorldTimeSeconds              = 0.0f;
	float DeltaRealTimeSeconds               = 0.0f;
	FIntPoint CursorPosition                 = FIntPoint::ZeroValue;
	FPlane GlobalClippingPlane               = FPlane(0, 0, 0, 0);
	FVector4f InvDeviceZToWorldZTransform    = FVector4f(0, 0, 0, 0);
	FVector4f DiffuseOverrideParameter       = FVector4f(0, 0, 0, 1);
	FVector4f NormalOverrideParameter        = FVector4f(0, 0, 0, 1);
	FVector4f SpecularOverrideParameter      = FVector4f(0, 0, 0, 1);
	FVector2f RoughnessOverrideParameter     = FVector2f(0, 1);
	FVector2f AmbientOcclusionOverrideParameter = FVector2f(0, 1);
	FVector3f TemporalLODTranslatedWorldViewOriginZero = FVector3f::ZeroVector;
	FVector3f TemporalLODTranslatedWorldViewOriginOne  = FVector3f::ZeroVector;
	float TemporalLODTransitionAlpha         = 0.0f;
	EDebugViewShaderMode DebugViewShaderMode = EDebugViewShaderMode::DVSM_None;
	uint64 FrameCounter                      = 0;
	uint32 FrameNumber                       = 0;
	float FOV                                = 0.0f;
	float MotionBlurMax                      = 0.0f;
	bool bUnlitViewmode                      = false;
	bool bShowOutOfBoundsPixels              = false;
	bool bNullifyWorldSpacePosition          = false;
	bool bReverseCulling                     = false;
	bool bCameraCut                          = false;
	bool bWorldIsPaused                      = false;
};

RENDERSCENE_API void SetupCommonViewUniformBufferParameters(FViewUniformShaderParameters& ViewUniformShaderParameters,
	const FIntPoint& InBufferSize,
	int32 NumMSAASamples,
	const FIntRect& InEffectiveViewRect,
	const FViewMatrices& InViewMatrices,
	const FViewMatrices& InPrevViewMatrices,
	const FSetupViewUniformParametersInputs& Inputs);

RENDERSCENE_API void SetupViewRectUniformBufferParameters(FViewUniformShaderParameters& ViewUniformShaderParameters,
	const FIntPoint& InBufferSize,
	const FIntRect& InEffectiveViewRect,
	const FViewMatrices& InViewMatrices,
	const FViewMatrices& InPrevViewMatrice,
	const FSetupViewUniformParametersInputs& Inputs);

RENDERSCENE_API FVector4f CreateInvDeviceZToWorldZTransform(const FMatrix& ProjMatrix);

/** Returns the scale and bias that bring NDC into 0..1 UV for a view rect inside a buffer */
RENDERSCENE_API FVector4f GetScreenPositionScaleBias(const FIntPoint& BufferSize, const FIntRect& ViewRect);
