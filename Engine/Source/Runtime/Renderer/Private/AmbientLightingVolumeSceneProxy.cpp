// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	FAmbientLightingVolumeSceneProxy implementation.
=============================================================================*/

#include "AmbientLightingVolumeSceneProxy.h"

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
	const FAmbientLightingVolumeBuildSettings& InSettings,
	const FAmbientLightingVolumeRenderData& InData,
	const FMatrix& InTransform,
	FAmbientLightingVolumeCaptureId InId,
	TRefCountPtr<FAmbientLightingVolumeViewFeedback> InViewFeedback)
	: FReflectionCaptureProxyBase(InSettings.bCopiesSourceCubemap ? EReflectionCaptureFillMode::RuntimeCubemapCopy : EReflectionCaptureFillMode::RuntimeSceneCapture)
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
	ApplyRenderData(InData);
	SetTransform(InTransform);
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
