// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	FAmbientLightingVolumeSceneProxy implementation.
=============================================================================*/

#include "AmbientLightingVolumeSceneProxy.h"
#include "Components/AmbientLightingVolumeComponent.h"

FLinearColor FAmbientLightingVolumeRenderData::SanitizeTint(const FLinearColor& In)
{
	auto SanitizeTintChannel = [](float Value)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, UAmbientLightingVolumeComponent::MaxTint) : 1.0f;
	};

	return FLinearColor(SanitizeTintChannel(In.R), SanitizeTintChannel(In.G), SanitizeTintChannel(In.B), 1.0);
}

float FAmbientLightingVolumeRenderData::SanitizeSoftTransitionDistance(float In)
{
	return FMath::IsFinite(In) ? FMath::Max(MinSoftTransitionDistance, In) : MinSoftTransitionDistance;
}

float FAmbientLightingVolumeRenderData::SanitizeCullDistance(float In)
{
	return FMath::IsFinite(In) ? FMath::Max(0.0f, In) : 0.0f;
}

float FAmbientLightingVolumeRenderData::ComputeCullDistanceFade(float Distance, float CullDistance, float FadeRange)
{
	if (CullDistance <= 0.0f)
	{
		return 1.0f;
	}
	if (Distance >= CullDistance)
	{
		return 0.0f;
	}
	if (FadeRange <= 0.0f)
	{
		return 1.0f;
	}
	return FMath::Clamp((CullDistance - Distance) / FadeRange, 0.0f, 1.0f);
}

int32 FAmbientLightingVolumeRenderData::SanitizeVolumeSortPriority(int32 In)
{
	return FMath::Clamp(In, -MaxAbsVolumeSortPriority, MaxAbsVolumeSortPriority);
}

bool FAmbientLightingVolumeRenderData::IsValidVolumeShape(UAmbientLightingVolumeComponentShape In)
{
	return In == UAmbientLightingVolumeComponentShape::Box || In == UAmbientLightingVolumeComponentShape::Sphere;
}

bool FAmbientLightingVolumeRenderData::IsValidVolumeBlendMode(UAmbientLightingVolumeComponentBlendMode In)
{
	return In == UAmbientLightingVolumeComponentBlendMode::Multiply || In == UAmbientLightingVolumeComponentBlendMode::AlphaBlend;
}

FAmbientLightingVolumeRenderData FAmbientLightingVolumeRenderData::FromComponent(const UAmbientLightingVolumeComponent& Component)
{
	UAmbientLightingVolumeComponentShape ComponentShape = Component.VolumeShape;
	if (!ensureMsgf(IsValidVolumeShape(ComponentShape),
		TEXT("Ambient lighting volume '%s' has an out of range VolumeShape (%d); treating it as Box."),
		*Component.GetPathName(), int32(ComponentShape)))
	{
		ComponentShape = UAmbientLightingVolumeComponentShape::Box;
	}

	UAmbientLightingVolumeComponentBlendMode ComponentBlendMode = Component.BlendMode;
	if (!ensureMsgf(IsValidVolumeBlendMode(ComponentBlendMode),
		TEXT("Ambient lighting volume '%s' has an out of range VolumeBlendMode (%d); treating it as Multiply."),
		*Component.GetPathName(), int32(ComponentBlendMode)))
	{
		ComponentBlendMode = UAmbientLightingVolumeComponentBlendMode::Multiply;
	}

	FAmbientLightingVolumeRenderData Data;
	Data.DiffuseTint					= SanitizeTint(Component.DiffuseTint);
	Data.SpecularTint					= SanitizeTint(Component.SpecularTint);
	Data.SoftTransitionDistance			= SanitizeSoftTransitionDistance(Component.SoftTransitionDistance);
	Data.CullDistance					= SanitizeCullDistance(Component.CullDistance);
	Data.CullDistanceFadeRange			= SanitizeCullDistance(Component.CullDistanceFadeRange);
	Data.VolumeShape					= static_cast<EAmbientLightingVolumeShape>(ComponentShape);
	Data.VolumeSortPriority				= int8(SanitizeVolumeSortPriority(Component.VolumeSortPriority));
	Data.bTintEnabled					= Component.bUseSkyLightingTint;
	Data.BlendMode						= static_cast<EAmbientLightingVolumeBlendMode>(ComponentBlendMode);
	return Data;
}

void FAmbientLightingVolumeSceneProxy::ApplyRenderData(const FAmbientLightingVolumeRenderData& InData)
{
	VolumeShape						= InData.VolumeShape;
	DiffuseTint						= InData.DiffuseTint;
	SpecularTint					= InData.SpecularTint;
	SoftTransitionDistance			= InData.SoftTransitionDistance;
	CullDistance					= InData.CullDistance;
	CullDistanceFadeRange			= InData.CullDistanceFadeRange;
	VolumeSortPriority				= InData.VolumeSortPriority;
	bTintEnabled					= InData.bTintEnabled;
	BlendMode						= (uint8)InData.BlendMode;

	Shape = EReflectionCaptureShape::Num;
	if (VolumeShape == EAmbientLightingVolumeShape::Box)
	{
		Shape = EReflectionCaptureShape::Box;
	}
	else if (VolumeShape == EAmbientLightingVolumeShape::Sphere)
	{
		Shape = EReflectionCaptureShape::Sphere;
	}
	else
	{
		// EReflectionCaptureShape::Plane is only supported by legacy reflection ReflectionCapture components
		checkNoEntry();
	}
}

FAmbientLightingVolumeSceneProxy::FAmbientLightingVolumeSceneProxy(UAmbientLightingVolumeComponent* InComponent)
	: FReflectionCaptureProxyBase(
		InComponent->CaptureSource == EAmbientLightingVolumeCaptureSource::SpecifiedCubemap
			? EReflectionCaptureFillMode::RuntimeCubemapCopy
			: EReflectionCaptureFillMode::RuntimeSceneCapture)
	, ComponentGT(InComponent)
{
	// Common reflection-capture settings
	PackedIndex = INDEX_NONE;
	SortedCaptureIndex = INDEX_NONE;

	Brightness = InComponent->Brightness;
	CaptureOffset = FVector3f(InComponent->CaptureOffset);

	EncodedHDRCubemap = nullptr;
	EncodedHDRAverageBrightness = 1.0f;

	// ALV specific scene capture settings
	if (InComponent->CaptureSource != EAmbientLightingVolumeCaptureSource::None)
	{
		bSceneCaptureContributesSpecular = InComponent->bApplySpecular;
		bSceneCaptureContributesDiffuse = InComponent->bApplyDiffuse;
		
		const bool bUsingSourceCubemap = (FillMode == EReflectionCaptureFillMode::RuntimeCubemapCopy);
		SourceCubemap = (bUsingSourceCubemap && InComponent->Cubemap) ? InComponent->Cubemap.Get() : nullptr;
		SourceCubemapRotation = FMath::DegreesToRadians(FRotator3f::ClampAxis(InComponent->SourceCubemapAngle));

		if (SourceCubemap)
		{
			// If we are using a specified UTextureCube, this ALV may be eligible to share a cubemap array slot with other ALVs using the same cubemap
			FXxHash64Builder Hasher;
			Hasher.Update(&SourceCubemap, sizeof(SourceCubemap));
			Hasher.Update(&SourceCubemapRotation, sizeof(SourceCubemapRotation));
			// Diffuse overwrites the slot's low mips, so it must not be shared with specular-only volumes
			Hasher.Update(&bSceneCaptureContributesDiffuse, sizeof(bSceneCaptureContributesDiffuse));
			SharedCubemapHash = Hasher.Finalize();
		}
		else
		{
			// If we are using a runtime capture, the hash is forced to zero to indicate this capture is ineligible for slot sharing
			SharedCubemapHash = FXxHash64();
		}
	}
	else
	{
		bSceneCaptureContributesSpecular = false;
		bSceneCaptureContributesDiffuse = false;
		SourceCubemap = nullptr;
		SourceCubemapRotation = 0.0f;
	}

	// ALV specific tint settings are initialized in ApplyRenderData.
	// Order matters here, SetTransform must be called after ApplyRenderData to re-derive InfluenceRadius based on the volume shape.
	ApplyRenderData(FAmbientLightingVolumeRenderData::FromComponent(*InComponent));
	SetTransform(InComponent->GetComponentTransform().ToMatrixWithScale());

	FString PathName = ComponentGT->GetPathName();
	Guid = FXxHash64::HashBuffer(*PathName, PathName.NumBytesWithoutNull());
}

FAmbientLightingVolumeSceneProxy::~FAmbientLightingVolumeSceneProxy()
{
}

bool FAmbientLightingVolumeSceneProxy::IsWithinCullDistanceOfAnyViewGT(float InCullDistanceGT) const
{
	if (FAmbientLightingVolumeRenderData::SanitizeCullDistance(InCullDistanceGT) <= 0.0f)
	{
		return true;
	}

	// The render thread trails the game thread by a frame or two, so allow a few frames before considering the volume culled, i.e. too far away from any views).
	constexpr uint32 MaxFrameLatency = 3;
	return (GFrameNumber - LastFrameWithinCullDistance.load(std::memory_order_relaxed)) <= MaxFrameLatency;
}

void FAmbientLightingVolumeSceneProxy::SetTransform(const FMatrix& InTransform)
{
	VolumeTransform.SetFromMatrix(InTransform);
	Position = FDFVector3(InTransform.GetOrigin());

	const FMatrix44f LocalToRelativeWorld = FMatrix44f(InTransform.RemoveTranslation());
	InverseTransform = LocalToRelativeWorld.Inverse();
	ScaleVector = LocalToRelativeWorld.GetScaleVector();

	// The ALV has no InfluenceRadius property, so derive a bounding radius from scale, matching the
	// ambient-lighting-volume cull radius (FAmbientLightingVolumeGPUInstanceData::GetMaximumScale): a
	// sphere uses its largest axis, a box uses the diagonal over its half-extents.
	InfluenceRadius = (Shape == EReflectionCaptureShape::Sphere) ? ScaleVector.GetMax() : ScaleVector.Size();
}
