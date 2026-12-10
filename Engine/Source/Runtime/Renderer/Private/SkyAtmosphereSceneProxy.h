// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Rendering/SkyAtmosphereCommonData.h"
#include "StateStream/SkyAtmosphereStateStream.h"

/** A scene sky atmosphere: the state stream components FSkyAtmosphereSceneExtension last applied, and the setup derived from them. */
class FSkyAtmosphereSceneProxy
{
public:
	FSkyAtmosphereSceneProxy(const UE::StateStream::SkyAtmosphere::FParametersComponent& InParameters, const UE::StateStream::SkyAtmosphere::FTransformComponent& InTransform);

	FLinearColor GetSkyLuminanceFactor() const { return Parameters.SkyLuminanceFactor; }
	FLinearColor GetSkyAndAerialPerspectiveLuminanceFactor() const { return Parameters.SkyAndAerialPerspectiveLuminanceFactor; }
	float GetAerialPespectiveViewDistanceScale() const { return Parameters.AerialPespectiveViewDistanceScale; }
	float GetHeightFogContribution() const { return Parameters.HeightFogContribution; }
	float GetAerialPerspectiveStartDepthKm() const { return Parameters.AerialPerspectiveStartDepth; }
	float GetTraceSampleCountScale() const { return Parameters.TraceSampleCountScale; }
	bool IsHoldout() const { return Parameters.bHoldout; }
	bool IsRenderedInMainPass() const { return Parameters.bRenderInMainPass; }
	bool IsStaticLightingBuilt() const { return Parameters.bStaticLightingBuilt; }

	const FAtmosphereSetup& GetAtmosphereSetup() const { return AtmosphereSetup; }

	FVector GetAtmosphereLightDirection(int32 AtmosphereLightIndex, const FVector& DefaultDirection) const
	{
		return Parameters.bOverrideAtmosphericLight[AtmosphereLightIndex] ? Parameters.OverrideAtmosphericLightDirection[AtmosphereLightIndex] : DefaultDirection;
	}

	void SetParameters(const UE::StateStream::SkyAtmosphere::FParametersComponent& InParameters);
	void UpdateTransform(const UE::StateStream::SkyAtmosphere::FTransformComponent& InTransform);
	void ApplyWorldOffset(const FVector3f& InOffset);

private:
	UE::StateStream::SkyAtmosphere::FParametersComponent Parameters;
	/** Kept to rebuild AtmosphereSetup when the parameters change. */
	UE::StateStream::SkyAtmosphere::FTransformComponent Transform;
	FAtmosphereSetup AtmosphereSetup;
};
