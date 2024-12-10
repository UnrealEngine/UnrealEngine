// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EngineDefines.h"
#include "ExponentialHeightFogStateStreamHandle.h"
#include "Rendering/ExponentialHeightFogData.h"
#include "StateStreamDefinitions.h"
#include "TransformStateStreamMath.h"
#include "ExponentialHeightFogStateStream.generated.h"

class UTextureCube;

inline bool StateStreamEquals(const FExponentialHeightFogData& A, const FExponentialHeightFogData& B);
inline void StateStreamInterpolate(FStateStreamInterpolateContext& Context, FExponentialHeightFogData& Out, const FExponentialHeightFogData& From, const FExponentialHeightFogData& To);

////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT(StateStreamStaticState)
struct FExponentialHeightFogStaticState
{
	GENERATED_USTRUCT_BODY()
};


////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT(StateStreamDynamicState)
struct FExponentialHeightFogDynamicState
{
	GENERATED_USTRUCT_BODY()

// private: // Should be private but complicates some of the code that needs support both this path and UComponent path

	UPROPERTY()
	float FogDensity;
	UPROPERTY()
	float FogHeightFalloff;
	UPROPERTY()
	FExponentialHeightFogData SecondFogData;
	UPROPERTY()
	FLinearColor FogInscatteringLuminance;
	UPROPERTY()
	FLinearColor SkyAtmosphereAmbientContributionColorScale;
	UPROPERTY()
	TObjectPtr<UTextureCube> InscatteringColorCubemap;
	UPROPERTY()
	float InscatteringColorCubemapAngle;
	UPROPERTY()
	FLinearColor InscatteringTextureTint;
	UPROPERTY()
	float FullyDirectionalInscatteringColorDistance;
	UPROPERTY()
	float NonDirectionalInscatteringColorDistance;
	UPROPERTY()
	float DirectionalInscatteringExponent;
	UPROPERTY()
	float DirectionalInscatteringStartDistance;
	UPROPERTY()
	FLinearColor DirectionalInscatteringLuminance;
	UPROPERTY()
	float FogMaxOpacity;
	UPROPERTY()
	float StartDistance;
	UPROPERTY()
	float EndDistance;
	UPROPERTY()
	float FogCutoffDistance;
	UPROPERTY()
	bool bEnableVolumetricFog;
	UPROPERTY()
	float VolumetricFogScatteringDistribution;
	UPROPERTY()
	FColor VolumetricFogAlbedo;
	UPROPERTY()
	FLinearColor VolumetricFogEmissive;
	UPROPERTY()
	float VolumetricFogExtinctionScale;
	UPROPERTY()
	float VolumetricFogDistance;
	UPROPERTY()
	float VolumetricFogStartDistance;
	UPROPERTY()
	float VolumetricFogNearFadeInDistance;
	UPROPERTY()
	float VolumetricFogStaticLightingScatteringIntensity;
	UPROPERTY()
	bool bOverrideLightColorsWithFogInscatteringColors;
	UPROPERTY()
	uint8 bHoldout : 1;
	UPROPERTY()
	uint8 bRenderInMainPass : 1;
	UPROPERTY()
	uint8 bVisibleInReflectionCaptures : 1;
	UPROPERTY()
	uint8 bVisibleInRealTimeSkyCaptures : 1;
	UPROPERTY()
	float Height;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

inline constexpr uint32 ExponentialHeightFogStateStreamId = 7;


////////////////////////////////////////////////////////////////////////////////////////////////////

class IExponentialHeightFogStateStream
{
public:
	DECLARE_STATESTREAM(ExponentialHeightFog)
	virtual FExponentialHeightFogHandle Game_CreateInstance(const FExponentialHeightFogStaticState& Ss, const FExponentialHeightFogDynamicState& Ds) = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

inline bool StateStreamEquals(const FExponentialHeightFogData& A, const FExponentialHeightFogData& B)
{
	return A.FogDensity == B.FogDensity && A.FogHeightFalloff == B.FogHeightFalloff && A.FogHeightOffset == B.FogHeightOffset;
}

inline void StateStreamInterpolate(FStateStreamInterpolateContext& Context, FExponentialHeightFogData& Out, const FExponentialHeightFogData& From, const FExponentialHeightFogData& To)
{
	StateStreamInterpolate(Context, Out.FogDensity, From.FogDensity, To.FogDensity);
	StateStreamInterpolate(Context, Out.FogHeightFalloff, From.FogHeightFalloff, To.FogHeightFalloff);
	StateStreamInterpolate(Context, Out.FogHeightOffset, From.FogHeightOffset, To.FogHeightOffset);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
