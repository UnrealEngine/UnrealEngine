// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalFogVolumeSceneProxy.h"
#include "Components/LocalFogVolumeComponent.h"

FLocalFogVolumeSceneProxy::FLocalFogVolumeSceneProxy(const UE::StateStream::LocalFogVolume::FParametersComponent& InParameters, const FTransform& InTransform)
{
	SetParameters(InParameters);
	SetTransform(InTransform);
}

void FLocalFogVolumeSceneProxy::SetParameters(const UE::StateStream::LocalFogVolume::FParametersComponent& InParameters)
{
	RadialFogExtinction = InParameters.RadialFogExtinction;
	HeightFogExtinction = InParameters.HeightFogExtinction;
	HeightFogFalloff = InParameters.HeightFogFalloff;
	HeightFogOffset = InParameters.HeightFogOffset;
	// FogSortPriority on the component is in [-127,127] and needs to be negated to match expected priority behavior.
	FogSortPriority = uint8(127 - int8(InParameters.FogSortPriority));
	FogStartDistance = InParameters.FogStartDistance;
	FogPhaseG = InParameters.FogPhaseG;
	FogAlbedo = InParameters.FogAlbedo;
	FogEmissive = InParameters.FogEmissive;
}

void FLocalFogVolumeSceneProxy::SetTransform(const FTransform& InTransform)
{
	FogTransform = InTransform;
	const float MaximumAxisScale = FogTransform.GetMaximumAxisScale() * ULocalFogVolumeComponent::GetBaseVolumeSize();
	FogTransform.SetScale3D(FVector(MaximumAxisScale, MaximumAxisScale, MaximumAxisScale));

	FogUniformScale = MaximumAxisScale;
}

