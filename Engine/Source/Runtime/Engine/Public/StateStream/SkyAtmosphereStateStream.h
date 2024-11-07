// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EngineDefines.h"
#include "SkyAtmosphereStateStreamHandle.h"
#include "StateStreamDefinitions.h"
#include "TransformStateStreamHandle.h"
#include "TransformStateStreamMath.h"
#include "SkyAtmosphereStateStream.generated.h"

enum class ESkyAtmosphereTransformMode : uint8;

////////////////////////////////////////////////////////////////////////////////////////////////////
// Static state for mesh instance. Can only be set upon creation

USTRUCT(StateStreamStaticState)
struct FSkyAtmosphereStaticState
{
	GENERATED_USTRUCT_BODY()
};


////////////////////////////////////////////////////////////////////////////////////////////////////
// Dynamic state for mesh instance. Can be updated inside ticks

USTRUCT()
struct FOverrideAtmosphericLight
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	uint8 EnabledMask;

	UPROPERTY()
	FVector Direction[NUM_ATMOSPHERE_LIGHTS];

	bool operator==(const FOverrideAtmosphericLight& O) const { return memcmp(this, &O, sizeof(FOverrideAtmosphericLight)) == 0; }
};

USTRUCT(StateStreamDynamicState)
struct FSkyAtmosphereDynamicState
{
	GENERATED_USTRUCT_BODY()

// private: // Should be private but complicates some of the code that needs support both this path and UComponent path

	UPROPERTY()
	ESkyAtmosphereTransformMode TransformMode;
	UPROPERTY()
	float BottomRadius;
	UPROPERTY()
	FColor GroundAlbedo;
	UPROPERTY()
	float AtmosphereHeight;
	UPROPERTY()
	float MultiScatteringFactor;
	UPROPERTY()
	float TraceSampleCountScale;
	UPROPERTY()
	float RayleighScatteringScale;
	UPROPERTY()
	FLinearColor RayleighScattering;
	UPROPERTY()
	float RayleighExponentialDistribution;
	UPROPERTY()
	float MieScatteringScale;
	UPROPERTY()
	FLinearColor MieScattering;
	UPROPERTY()
	float MieAbsorptionScale;
	UPROPERTY()
	FLinearColor MieAbsorption;
	UPROPERTY()
	float MieAnisotropy;
	UPROPERTY()
	float MieExponentialDistribution;
	UPROPERTY()
	float OtherAbsorptionScale;
	UPROPERTY()
	FLinearColor OtherAbsorption;
	UPROPERTY()
	float OtherTentDistributionTipAltitude = 0.0f;
	UPROPERTY()
	float OtherTentDistributionTipValue = 0.0f;
	UPROPERTY()
	float OtherTentDistributionWidth = 1.0f;
	UPROPERTY()
	FLinearColor SkyLuminanceFactor;
	UPROPERTY()
	FLinearColor SkyAndAerialPerspectiveLuminanceFactor;
	UPROPERTY()
	float AerialPespectiveViewDistanceScale;
	UPROPERTY()
	float HeightFogContribution;
	UPROPERTY()
	float TransmittanceMinLightElevationAngle;
	UPROPERTY()
	float AerialPerspectiveStartDepth;
	UPROPERTY()
	uint8 bHoldout : 1;
	UPROPERTY()
	uint8 bRenderInMainPass : 1;
	UPROPERTY()
	uint8 bBuilt : 1;

	UPROPERTY()
	FTransform ComponentTransform;

	UPROPERTY()
	FOverrideAtmosphericLight OverrideAtmosphericLight;

	//UPROPERTY()
	//bool OverrideAtmosphericLight[NUM_ATMOSPHERE_LIGHTS];

	//UPROPERTY()
	//FVector OverrideAtmosphericLightDirection[NUM_ATMOSPHERE_LIGHTS];
};


////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesh state stream id used for registering dependencies and find statestream

inline constexpr uint32 SkyAtmosphereStateStreamId = 6;


////////////////////////////////////////////////////////////////////////////////////////////////////
// Interface for creating mesh instances

class ISkyAtmosphereStateStream
{
public:
	DECLARE_STATESTREAM(SkyAtmosphere)
	virtual FSkyAtmosphereHandle Game_CreateInstance(const FSkyAtmosphereStaticState& Ss, const FSkyAtmosphereDynamicState& Ds) = 0;
};
