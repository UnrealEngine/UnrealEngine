// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "EntityStateStream.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "ViewUniformShaderConstants.h"

/** The sky atmosphere state stream: its entity and the components USkyAtmosphereComponent publishes on it. */
namespace UE::StateStream::SkyAtmosphere
{
	/** A scene sky atmosphere: the renderer adds it to the scene when it consumes the entity. */
	struct FEntity
	{
		/** Registration order: the scene renders the atmosphere with the highest serial. */
		uint64 Serial = 0;

		DECLARE_ENTITY_REGISTERED_NAME(SkyAtmosphereEntity);
	};

	/** USkyAtmosphereComponent's settings, as the component holds them. */
	struct FParametersComponent
	{
		float BottomRadius = 0.0f;
		float AtmosphereHeight = 0.0f;
		float MultiScatteringFactor = 0.0f;
		/** Linear, from the component's sRGB ground albedo. */
		FLinearColor GroundAlbedo = FLinearColor::Black;
		float RayleighScatteringScale = 0.0f;
		FLinearColor RayleighScattering = FLinearColor::Black;
		float RayleighExponentialDistribution = 1.0f;
		float MieScatteringScale = 0.0f;
		FLinearColor MieScattering = FLinearColor::Black;
		float MieAbsorptionScale = 0.0f;
		FLinearColor MieAbsorption = FLinearColor::Black;
		float MieAnisotropy = 0.0f;
		float MieExponentialDistribution = 1.0f;
		float OtherAbsorptionScale = 0.0f;
		FLinearColor OtherAbsorption = FLinearColor::Black;
		float OtherTentTipAltitude = 0.0f;
		float OtherTentTipValue = 0.0f;
		float OtherTentWidth = 1.0f;
		FLinearColor SkyLuminanceFactor = FLinearColor::White;
		FLinearColor SkyAndAerialPerspectiveLuminanceFactor = FLinearColor::White;
		float AerialPespectiveViewDistanceScale = 1.0f;
		float HeightFogContribution = 1.0f;
		float TransmittanceMinLightElevationAngle = -90.0f;
		float AerialPerspectiveStartDepth = 0.1f;
		FVector OverrideAtmosphericLightDirection[NUM_ATMOSPHERE_LIGHTS] = {};
		float TraceSampleCountScale = 1.0f;
		bool bOverrideAtmosphericLight[NUM_ATMOSPHERE_LIGHTS] = {};
		bool bHoldout = false;
		bool bRenderInMainPass = true;
		bool bStaticLightingBuilt = false;

		// Override directions snap: a blend of opposite directions passes through zero.
		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(BottomRadius, AtmosphereHeight, MultiScatteringFactor, GroundAlbedo, RayleighScatteringScale, RayleighScattering,
			RayleighExponentialDistribution, MieScatteringScale, MieScattering, MieAbsorptionScale, MieAbsorption, MieAnisotropy, MieExponentialDistribution,
			OtherAbsorptionScale, OtherAbsorption, OtherTentTipAltitude, OtherTentTipValue, OtherTentWidth, SkyLuminanceFactor, SkyAndAerialPerspectiveLuminanceFactor,
			AerialPespectiveViewDistanceScale, HeightFogContribution, TransmittanceMinLightElevationAngle, AerialPerspectiveStartDepth, TraceSampleCountScale);
	};

	struct FTransformComponent
	{
		FTransform Transform;
		/** ESkyAtmosphereTransformMode. */
		uint8 TransformMode = 0;

		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(Transform);
	};
}
