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

int32 FAmbientLightingVolumeRenderData::SanitizeVolumeSortPriority(int32 In)
{
	return FMath::Clamp(In, -MaxAbsVolumeSortPriority, MaxAbsVolumeSortPriority);
}

uint8 FAmbientLightingVolumeRenderData::PackVolumeSortPriority(int32 In)
{
	return uint8(MaxAbsVolumeSortPriority - int8(SanitizeVolumeSortPriority(In)));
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
	Data.Tint							= SanitizeTint(Component.Tint);
	Data.SpecularTint					= SanitizeTint(Component.SpecularTint);
	Data.SoftTransitionDistance			= SanitizeSoftTransitionDistance(Component.SoftTransitionDistance);
	Data.VolumeShape					= static_cast<EAmbientLightingVolumeShape>(ComponentShape);
	Data.VolumeSortPriority				= PackVolumeSortPriority(Component.VolumeSortPriority);
	Data.bTintEnabled					= Component.bUseSkyLightingTint;
	Data.BlendMode						= static_cast<EAmbientLightingVolumeBlendMode>(ComponentBlendMode);
	return Data;
}

void FAmbientLightingVolumeSceneProxy::ApplyRenderData(const FAmbientLightingVolumeRenderData& InData)
{
	VolumeShape						= InData.VolumeShape;
	Tint							= InData.Tint;
	SpecularTint					= InData.SpecularTint;
	SoftTransitionDistance			= InData.SoftTransitionDistance;
	VolumeSortPriority				= InData.VolumeSortPriority;
	bTintEnabled					= InData.bTintEnabled;
	BlendMode						= (uint8)InData.BlendMode;

	Shape = EReflectionCaptureShape::Num;
	if (VolumeShape == EAmbientLightingVolumeShape::Box)
	{
		Shape = EReflectionCaptureShape::Box;
		BoxTransitionDistance = SoftTransitionDistance;
	}
	else if (VolumeShape == EAmbientLightingVolumeShape::Sphere)
	{
		Shape = EReflectionCaptureShape::Sphere;
		BoxTransitionDistance = 0.0f;
	}
	else
	{
		checkNoEntry();
	}
}

FAmbientLightingVolumeSceneProxy::FAmbientLightingVolumeSceneProxy(UAmbientLightingVolumeComponent* InComponent)
	: FReflectionCaptureProxyBase(
		InComponent->CaptureSource == EAmbientLightingVolumeCaptureSource::SpecifiedCubemap
			? EReflectionCaptureFillMode::RuntimeCubemapCopy
			: EReflectionCaptureFillMode::RuntimeSceneCapture)
	, ComponentGT(InComponent)
	, bSceneCaptureEnabled(InComponent->CaptureSource != EAmbientLightingVolumeCaptureSource::None)
	, bSceneCaptureContributesDiffuse(InComponent->bMobileDiffuseFromCapture)
{
	// Initialize common reflection-capture settings
	PackedIndex = INDEX_NONE;
	SortedCaptureIndex = INDEX_NONE;

	Brightness = InComponent->Brightness;
	CaptureOffset = FVector3f(InComponent->CaptureOffset);

	EncodedHDRCubemap = nullptr;			// A runtime capture has no baked encoded HDR cubemap.
	EncodedHDRAverageBrightness = 1.0f;

	const bool bUsingSourceCubemap = FillMode == EReflectionCaptureFillMode::RuntimeCubemapCopy;
	SourceCubemap = (bUsingSourceCubemap && InComponent->Cubemap) ? InComponent->Cubemap.Get() : nullptr;
	SourceCubemapRotation = FMath::DegreesToRadians(InComponent->SourceCubemapAngle);

	// Ordering matters: SetTransform derives InfluenceRadius from Shape, which ApplyRenderData establishes.
	ApplyRenderData(FAmbientLightingVolumeRenderData::FromComponent(*InComponent));
	SetTransform(InComponent->GetComponentTransform().ToMatrixWithScale());

	FString PathName = ComponentGT->GetPathName();
	Guid = FXxHash64::HashBuffer(*PathName, PathName.NumBytesWithoutNull());
}

FAmbientLightingVolumeSceneProxy::~FAmbientLightingVolumeSceneProxy()
{
}

void FAmbientLightingVolumeSceneProxy::SetTransform(const FMatrix& InTransform)
{
	VolumeTransform.SetFromMatrix(InTransform);

	Position = FDFVector3(InTransform.GetOrigin());

	const FMatrix44f LocalToRelativeWorld = FMatrix44f(InTransform.RemoveTranslation());
	BoxTransform = LocalToRelativeWorld.Inverse();

	const FVector3f ScaleVector = LocalToRelativeWorld.GetScaleVector();
	BoxScales = ScaleVector;

	// The ALV has no InfluenceRadius property, so derive a bounding radius from scale, matching the
	// ambient-lighting-volume cull radius (FAmbientLightingVolumeGPUInstanceData::GetMaximumScale): a
	// sphere uses its largest axis, a box uses the diagonal over its half-extents. TODO confirm accuracy
	InfluenceRadius = (Shape == EReflectionCaptureShape::Sphere) ? ScaleVector.GetMax() : ScaleVector.Size();
}
