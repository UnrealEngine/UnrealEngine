// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rendering/AmbientLightingVolumeState.h"
#include "AmbientLightingVolumeSceneProxy.h"
#include "Components/AmbientLightingVolumeComponent.h"
#include "CoreGlobals.h"
#include "Engine/TextureCube.h"
#include "Math/Rotator.h"

FAmbientLightingVolumeBuildSettings FAmbientLightingVolumeBuildSettings::FromComponent(const UAmbientLightingVolumeComponent& Component)
{
	FAmbientLightingVolumeBuildSettings Settings;
	Settings.bCopiesSourceCubemap = Component.CaptureSource == EAmbientLightingVolumeCaptureSource::SpecifiedCubemap;
	Settings.Brightness = Component.Brightness;
	Settings.CaptureOffset = FVector3f(Component.CaptureOffset);

	if (Component.CaptureSource != EAmbientLightingVolumeCaptureSource::None)
	{
		Settings.bSceneCaptureContributesSpecular = Component.bApplySpecular;
		Settings.bSceneCaptureContributesDiffuse = Component.bApplyDiffuse;
		Settings.SourceCubemapRotation = FMath::DegreesToRadians(FRotator3f::ClampAxis(Component.SourceCubemapAngle));

		const UTextureCube* SourceCubemap = Settings.bCopiesSourceCubemap ? Component.Cubemap.Get() : nullptr;
		if (SourceCubemap)
		{
			// If we are using a specified UTextureCube, this ALV may be eligible to share a cubemap array slot with other ALVs using the same cubemap
			FXxHash64Builder Hasher;
			Hasher.Update(&SourceCubemap, sizeof(SourceCubemap));
			Hasher.Update(&Settings.SourceCubemapRotation, sizeof(Settings.SourceCubemapRotation));
			// Diffuse overwrites the slot's low mips, so it must not be shared with specular-only volumes
			Hasher.Update(&Settings.bSceneCaptureContributesDiffuse, sizeof(Settings.bSceneCaptureContributesDiffuse));
			Settings.SharedCubemapHash = Hasher.Finalize();
		}
	}

	const FString PathName = Component.GetPathName();
	Settings.Guid = FXxHash64::HashBuffer(*PathName, PathName.NumBytesWithoutNull());
	return Settings;
}

bool FAmbientLightingVolumeViewFeedback::IsWithinCullDistanceOfAnyViewGT(float CullDistance) const
{
	if (FAmbientLightingVolumeRenderData::SanitizeCullDistance(CullDistance) <= 0.0f)
	{
		return true;
	}

	// The render thread trails the game thread by a frame or two, so allow a few frames before considering the volume culled, i.e. too far away from any views).
	constexpr uint32 MaxFrameLatency = 3;
	return (GFrameNumber - LastFrameWithinCullDistance.load(std::memory_order_relaxed)) <= MaxFrameLatency;
}
