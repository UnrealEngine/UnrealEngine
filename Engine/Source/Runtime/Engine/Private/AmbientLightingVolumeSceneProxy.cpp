// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	FAmbientLightingVolumeSceneProxy implementation.
=============================================================================*/

#include "AmbientLightingVolumeSceneProxy.h"
#include "Components/AmbientLightingVolumeComponent.h"



FAmbientLightingVolumeSceneProxy::FAmbientLightingVolumeSceneProxy(const UAmbientLightingVolumeComponent* InComponent)
	: VolumeShape(uint8(InComponent->VolumeShape))
	, Tint(InComponent->Tint)
	, SoftTransitionDistance(FMath::Max(0.1f, InComponent->SoftTransitionDistance))
	, VolumeSortPriority(uint8(127 - int8(InComponent->VolumeSortPriority))) // VolumeSortPriority on the component is in [-127,127] and needs to be negated to match expected priority behavior.
{
	// The clamp covering every write path: direct property edits, Sequencer tracks and serialized data. 
	// It shares the component upper bound, and additionally rejects non finite values.
	auto SanitizeTintChannel = [](float Value)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, UAmbientLightingVolumeComponent::MaxTint) : 1.0f;
	};

	// Alpha is left untouched: it is never read by the proxy, the GPU instance data or any shader.
	Tint.R = SanitizeTintChannel(Tint.R);
	Tint.G = SanitizeTintChannel(Tint.G);
	Tint.B = SanitizeTintChannel(Tint.B);

	UpdateComponentTransform(InComponent->GetComponentTransform());
}

FAmbientLightingVolumeSceneProxy::~FAmbientLightingVolumeSceneProxy()
{
}

void FAmbientLightingVolumeSceneProxy::UpdateComponentTransform(const FTransform& Transform)
{
	VolumeTransform = Transform;
}
