// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	FAmbientLightingVolumeSceneProxy implementation.
=============================================================================*/

#include "AmbientLightingVolumeSceneProxy.h"
#include "Components/AmbientLightingVolumeComponent.h"

FAmbientLightingVolumeSceneProxy::FAmbientLightingVolumeSceneProxy(UAmbientLightingVolumeComponent* InComponent)
	: FReflectionCaptureProxyBase(EReflectionCaptureProxyType::Runtime)
	, ComponentGT(InComponent)
	, VolumeShape(static_cast<EAmbientLightingVolumeShape>(InComponent->VolumeShape))
	, Tint(InComponent->Tint)
	, SoftTransitionDistance(FMath::Max(0.1f, InComponent->SoftTransitionDistance))
	, VolumeSortPriority(uint8(127 - int8(InComponent->VolumeSortPriority))) // VolumeSortPriority on the component is in [-127,127] and needs to be negated to match expected priority behavior.
	, bTintEnabled(InComponent->bUseSkyLightingTint)
	, bRuntimeCaptureEnabled(InComponent->bUseRuntimeReflectionCapture)
	, bRuntimeCaptureContributesDiffuse(InComponent->bMobileDiffuseFromCapture)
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

	// Initialize reflection capture shape settings
	Shape = EReflectionCaptureShape::Num;
	if (VolumeShape == EAmbientLightingVolumeShape::Box)
	{
		Shape = EReflectionCaptureShape::Box;
		BoxTransitionDistance = SoftTransitionDistance;
	}
	else if (VolumeShape == EAmbientLightingVolumeShape::Sphere)
	{
		Shape = EReflectionCaptureShape::Sphere;
	}
	else
	{
		checkNoEntry();
	}

	// Initialize common reflection-capture settings
	PackedIndex = INDEX_NONE;
	SortedCaptureIndex = INDEX_NONE;

	Brightness = InComponent->Brightness;
	CaptureOffset = FVector3f(InComponent->CaptureOffset);

	EncodedHDRCubemap = nullptr;			// A runtime capture has no baked encoded HDR cubemap.
	EncodedHDRAverageBrightness = 1.0f;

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
