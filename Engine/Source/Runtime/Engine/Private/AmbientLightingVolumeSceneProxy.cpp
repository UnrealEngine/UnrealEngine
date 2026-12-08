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

FAmbientLightingVolumeSceneProxy::FAmbientLightingVolumeSceneProxy(
	UAmbientLightingVolumeComponent* InComponent, 
	const FAmbientLightingVolumeBuildSettings& InSettings,
	FAmbientLightingVolumeCaptureId InId, 
	TRefCountPtr<FAmbientLightingVolumeViewFeedback> InViewFeedback)
	: FReflectionCaptureProxyBase(InSettings.bCopiesSourceCubemap ? EReflectionCaptureFillMode::RuntimeCubemapCopy : EReflectionCaptureFillMode::RuntimeSceneCapture)
	, ComponentGT(InComponent)
	, Id(InId)
	, ViewFeedback(MoveTemp(InViewFeedback))
{
	// Common reflection-capture settings
	PackedIndex = INDEX_NONE;
	SortedCaptureIndex = INDEX_NONE;

	Brightness = InSettings.Brightness;
	CaptureOffset = InSettings.CaptureOffset;

	EncodedHDRCubemap = nullptr;
	EncodedHDRAverageBrightness = 1.0f;

	bSceneCaptureContributesSpecular = InSettings.bSceneCaptureContributesSpecular;
	bSceneCaptureContributesDiffuse = InSettings.bSceneCaptureContributesDiffuse;
	Guid = InSettings.Guid;

	// ALV specific tint settings are initialized in ApplyRenderData.
	// Order matters here, SetTransform must be called after ApplyRenderData to re-derive InfluenceRadius based on the volume shape.
	ApplyRenderData(FAmbientLightingVolumeRenderData::FromComponent(*InComponent));
	SetTransform(InComponent->GetComponentTransform().ToMatrixWithScale());
}

FAmbientLightingVolumeSceneProxy::~FAmbientLightingVolumeSceneProxy()
{
}

void FAmbientLightingVolumeSceneProxy::SetTransform(const FMatrix& InTransform)
{
	VolumeTransform.SetFromMatrix(InTransform);
	Position = FDFVector3(InTransform.GetOrigin());

	const FMatrix44f LocalToRelativeWorld = FMatrix44f(InTransform.RemoveTranslation());
	InverseTransform = LocalToRelativeWorld.Inverse();
	ScaleVector = LocalToRelativeWorld.GetScaleVector();

	// The ALV has no InfluenceRadius property, so derive a bounding radius from scale.
	// A sphere uses its largest axis, a box uses the diagonal over its half-extents.
	InfluenceRadius = (Shape == EReflectionCaptureShape::Sphere) ? ScaleVector.GetMax() : ScaleVector.Size();
}
