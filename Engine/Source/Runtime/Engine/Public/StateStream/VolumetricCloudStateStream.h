// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "StateStreamGameInterface.h"

class FMaterialRenderProxy;

/** The volumetric cloud state stream: its entity and the components UVolumetricCloudComponent publishes on it. */
namespace UE::StateStream::VolumetricCloud
{
	/** A scene volumetric cloud: the renderer adds it to the scene when it consumes the entity. */
	struct FEntity
	{
		/** Registration order: the scene renders the cloud with the highest serial. */
		uint64 Serial = 0;

		DECLARE_ENTITY_REGISTERED_NAME(VolumetricCloudEntity);
	};

	/** UVolumetricCloudComponent's settings. Distances are in kilometers. */
	struct FParametersComponent
	{
		float LayerBottomAltitudeKm = 0.0f;
		float LayerHeightKm = 0.0f;
		float TracingStartMaxDistance = 0.0f;
		float TracingStartDistanceFromCamera = 0.0f;
		/** EVolumetricCloudTracingMaxDistanceMode. */
		uint8 TracingMaxDistanceMode = 0;
		float TracingMaxDistance = 0.0f;
		float PlanetRadiusKm = 0.0f;
		FColor GroundAlbedo = FColor::Black;
		bool bUsePerSampleAtmosphericLightTransmittance = false;
		bool bHoldout = false;
		bool bRenderInMainPass = true;
		bool bVisibleInRealTimeSkyCaptures = true;
		float SkyLightCloudBottomOcclusion = 0.0f;
		float ViewSampleCountScale = 1.0f;
		float ReflectionViewSampleCountScale = 1.0f;
		float ShadowViewSampleCountScale = 1.0f;
		float ShadowReflectionViewSampleCountScale = 1.0f;
		float ShadowTracingDistance = 0.0f;
		float StopTracingTransmittanceThreshold = 0.0f;
		float AerialPespectiveMieScatteringStartDistance = 0.0f;
		float AerialPespectiveMieScatteringFadeDistance = 0.0f;
		float AerialPespectiveRayleighScatteringStartDistance = 0.0f;
		float AerialPespectiveRayleighScatteringFadeDistance = 0.0f;

		// The mode, the flags and the FColor ground albedo, which the shaders read as is, snap. TracingMaxDistance snaps with its mode:
		// a blend of distances measured from the layer entry and from the camera means neither.
		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(LayerBottomAltitudeKm, LayerHeightKm, TracingStartMaxDistance, TracingStartDistanceFromCamera, PlanetRadiusKm,
			SkyLightCloudBottomOcclusion, ViewSampleCountScale, ReflectionViewSampleCountScale, ShadowViewSampleCountScale, ShadowReflectionViewSampleCountScale,
			ShadowTracingDistance, StopTracingTransmittanceThreshold, AerialPespectiveMieScatteringStartDistance, AerialPespectiveMieScatteringFadeDistance,
			AerialPespectiveRayleighScatteringStartDistance, AerialPespectiveRayleighScatteringFadeDistance);
	};

	/** Separate from the parameters: their setters never rematerialize the material's render proxy. */
	struct FMaterialComponent
	{
		/** Null when the component has no material. Its material is kept alive by UVolumetricCloudComponent::SceneProxyMaterial, as a light function's by its light. */
		FMaterialRenderProxy* MaterialProxy = nullptr;
	};
}
