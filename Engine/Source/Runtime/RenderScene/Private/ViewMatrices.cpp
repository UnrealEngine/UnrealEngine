// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewMatrices.h"
#include "HAL/IConsoleManager.h"
#include "Math/InverseRotationMatrix.h"
#include "RHI.h"

static TAutoConsoleVariable<int32> CVarOrthoCalculateDepthThicknessScaling(
	TEXT("r.Ortho.CalculateDepthThicknessScaling"),
	1,
	TEXT("Whether to automatically derive the depth thickness test scale from the Near/FarPlane difference.\n")
	TEXT("0: Disabled (use scaling specified by r.Ortho.DepthThicknessScale)\n")
	TEXT("1: Enabled (default)"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static float GOrthographicDepthThicknessScale = 0.001f;
static FAutoConsoleVariableRef CVarOrthographicDepthThicknessScale(
	TEXT("r.Ortho.DepthThicknessScale"),
	GOrthographicDepthThicknessScale,
	TEXT("Orthographic scene depth scales proportionally lower than perspective, typically on a scale of 1/100")
	TEXT("Use this value to tweak the scale of depth thickness testing values simultaneously across various screen trace passes"),
	ECVF_RenderThreadSafe);

void FViewMatrices::Init(const FMinimalInitializer& Initializer)
{
	FMatrix ViewRotationMatrix = Initializer.ViewRotationMatrix;
	const FVector ViewRotationScaling = ViewRotationMatrix.ExtractScaling();
	ensureMsgf(FVector::Distance(ViewRotationScaling, FVector::OneVector) < UE_KINDA_SMALL_NUMBER, TEXT("ViewRotation matrix accumulated scaling (%f, %f, %f)"), ViewRotationScaling.X, ViewRotationScaling.Y, ViewRotationScaling.Z);

	// Adjust the projection matrix for the current RHI.
	ViewToClip = AdjustProjectionMatrixForRHI(Initializer.ProjectionMatrix);
	ClipToView = InvertProjectionMatrix(ViewToClip);
	ScreenToClipMatrix = ScreenToClipProjectionMatrix();

	FVector LocalViewOrigin = Initializer.ViewOrigin;
	if (!ViewRotationMatrix.GetOrigin().IsNearlyZero(0.0f))
	{
		LocalViewOrigin += ViewRotationMatrix.InverseTransformPosition(FVector::ZeroVector);
		ViewRotationMatrix = ViewRotationMatrix.RemoveTranslation();
	}

	WorldToView = FTranslationMatrix(-LocalViewOrigin) * ViewRotationMatrix;
	HMDViewMatrixNoRoll = Initializer.ViewRotationMatrix;

	// Compute the view projection matrix and its inverse.
	WorldToClip = GetWorldToView() * GetViewToClip();

	// For precision reasons the view matrix inverse is calculated independently.
	ViewToWorld = ViewRotationMatrix.GetTransposed() * FTranslationMatrix(LocalViewOrigin);
	ClipToWorld = ClipToView * ViewToWorld;

	// Translate world-space so its origin is at ViewOrigin for improved precision.
	ViewOrigin = LocalViewOrigin;
	PreViewTranslation = -LocalViewOrigin;
	CameraToViewTarget = Initializer.CameraToViewTarget;

	FMatrix LocalTranslatedViewMatrix = ViewRotationMatrix;
	FMatrix LocalInvTranslatedViewMatrix = LocalTranslatedViewMatrix.GetTransposed();

	// Compute a transform from view origin centered world-space to clip space.
	TranslatedViewMatrix = LocalTranslatedViewMatrix;
	InvTranslatedViewMatrix = LocalInvTranslatedViewMatrix;

	OverriddenTranslatedViewMatrix = LocalTranslatedViewMatrix;
	OverriddenInvTranslatedViewMatrix = LocalInvTranslatedViewMatrix;

	TranslatedWorldToClip = LocalTranslatedViewMatrix * ViewToClip;
	ClipToTranslatedWorld = ClipToView * LocalInvTranslatedViewMatrix;

	// Compute screen scale factors.
	// Stereo renders at half horizontal resolution, but compute shadow resolution based on full resolution.
	const bool bStereo = IsStereoEyePass(Initializer.StereoPass);
	const float ScreenXScale = bStereo ? 2.0f : 1.0f;
	if (IsPerspectiveProjection())
	{
		ProjectionScale.X = ScreenXScale * FMath::Abs(ViewToClip.M[0][0]);
		ProjectionScale.Y = FMath::Abs(ViewToClip.M[1][1]);
		PerProjectionDepthThicknessScale = 1.0f;
	}
	else
	{
		//No FOV for ortho so do not scale
		ProjectionScale = FVector2D(ScreenXScale, 1.0f);

		if (CVarOrthoCalculateDepthThicknessScaling.GetValueOnAnyThread())
		{
			int8 Exponent = -FMath::Clamp(FMath::LogX(10, FMath::Abs(ClipToView.M[2][2])), 0, 9);
			PerProjectionDepthThicknessScale = FMath::Pow(10, (float)Exponent);
		}
		else
		{
			PerProjectionDepthThicknessScale = GOrthographicDepthThicknessScale;
		}
	}
	ScreenScale = FMath::Max(
		Initializer.ConstrainedViewRect.Size().X * 0.5f * ProjectionScale.X,
		Initializer.ConstrainedViewRect.Size().Y * 0.5f * ProjectionScale.Y
	);

	FirstPersonParams = Initializer.FirstPersonParams;

	if (FirstPersonParams.bUseParameters)
	{
		// The projection matrix uses 1/tan(HalfFOV) on the X and Y components in view space, so in order to cancel out the existing FOV and achieve a different first person FOV, we do
		//		(1 / tan(HalfFirstPersonFOV)) / (1 / tan(HalfFOV)) 
		// which is equivalent to
		//		tan(HalfFOV) / tan(HalfFirstPersonFOV)
		// This correction factor should be independent of the actual aspect ratio used on the original projection matrix. As the FOV correction needs to be done in view space, we can conveniently
		// also use this opportunity to scale down the first person geometry towards the camera. The geometry takes up the same solid angle from the perspective of the camera and therefore appears the
		// same size while taking up a smaller range in the depth buffer, reducing the likelihood of intersections with the scene.
		const float FOVCorrectionFactor = FirstPersonParams.FOVCorrectionFactor;
		const FVector ScaleVector = FVector(FOVCorrectionFactor, FOVCorrectionFactor, 1.0f) * FirstPersonParams.Scale;
		WorldToFirstPerson = TranslatedViewMatrix * FScaleMatrix(ScaleVector) * InvTranslatedViewMatrix;
		FirstPersonToWorld = TranslatedViewMatrix * FScaleMatrix(ScaleVector.Reciprocal()) * InvTranslatedViewMatrix;
	}
}

FViewMatrices::FViewMatrices(const FMinimalInitializer& Initializer) : FViewMatrices()
{
	Init(Initializer);
}

void FViewMatrices::UpdateViewMatrix(const FVector& ViewLocation, const FRotator& ViewRotation)
{
	ViewOrigin = ViewLocation;

	FMatrix ViewPlanesMatrix = FMatrix(
		FPlane(0, 0, 1, 0),
		FPlane(1, 0, 0, 0),
		FPlane(0, 1, 0, 0),
		FPlane(0, 0, 0, 1));

	const FMatrix ViewRotationMatrix = FInverseRotationMatrix(ViewRotation) * ViewPlanesMatrix;

	WorldToView = FTranslationMatrix(-ViewLocation) * ViewRotationMatrix;
	ViewToWorld = ViewRotationMatrix.GetTransposed() * FTranslationMatrix(ViewLocation);

	// Duplicate HMD rotation matrix with roll removed
	FRotator HMDViewRotation = ViewRotation;
	HMDViewRotation.Roll = 0.f;
	HMDViewMatrixNoRoll = FInverseRotationMatrix(HMDViewRotation) * ViewPlanesMatrix;

	PreViewTranslation = -ViewOrigin;

	TranslatedViewMatrix = ViewRotationMatrix;
	InvTranslatedViewMatrix = TranslatedViewMatrix.GetTransposed();

	OverriddenTranslatedViewMatrix = ViewRotationMatrix;
	OverriddenInvTranslatedViewMatrix = OverriddenTranslatedViewMatrix.GetTransposed();;

	RecomputeDerivedMatrices();
}

FMatrix FViewMatrices::ScreenToClipProjectionMatrix() const
{
	//Screen to clip matrix should not utilise scene depth for the w component in ortho projections, but is needed for perspective
	if (IsPerspectiveProjection())
	{
		return FMatrix(
			FPlane(1, 0, 0, 0),
			FPlane(0, 1, 0, 0),
			FPlane(0, 0, ViewToClip.M[2][2], 1.0f),
			FPlane(0, 0, ViewToClip.M[3][2], 0.0f));
	}
	else
	{
		return FMatrix(
			FPlane(1, 0, 0, 0),
			FPlane(0, 1, 0, 0),
			FPlane(0, 0, ViewToClip.M[2][2], 0.0f),
			FPlane(0, 0, ViewToClip.M[3][2], 1.0f));
	}
}

void FViewMatrices::OverrideTranslatedViewMatrix(const FMatrix& InTranslatedViewMatrix)
{
	OverriddenTranslatedViewMatrix = InTranslatedViewMatrix;
	WorldToView = FTranslationMatrix(-ViewOrigin) * InTranslatedViewMatrix;
	ViewToWorld = WorldToView.Inverse();
	OverriddenInvTranslatedViewMatrix = OverriddenTranslatedViewMatrix.Inverse();
}

void FViewMatrices::UpdatePlanarReflectionViewMatrix(const FViewMatrices& SourceViewMatrices, const FMirrorMatrix& MirrorMatrix)
{
	// This is a subset of the FSceneView ctor that recomputes the transforms changed by late updating the parent camera (in UpdateViewMatrix)
	const FMatrix LocalViewMatrix(MirrorMatrix * SourceViewMatrices.GetWorldToView());
	HMDViewMatrixNoRoll = LocalViewMatrix.RemoveTranslation();

	ViewOrigin = LocalViewMatrix.InverseTransformPosition(FVector::ZeroVector);
	PreViewTranslation = -ViewOrigin;

	WorldToView = FTranslationMatrix(-ViewOrigin) * HMDViewMatrixNoRoll;
	//ViewToWorld = FTranslationMatrix(-WorldToView.GetOrigin()) * WorldToView.RemoveTranslation().GetTransposed();

	ViewToWorld = HMDViewMatrixNoRoll.GetTransposed() * FTranslationMatrix(ViewOrigin);

	WorldToClip = GetWorldToView() * GetViewToClip();
	ClipToWorld = GetClipToView() * ViewToWorld;

	OverriddenTranslatedViewMatrix = TranslatedViewMatrix = HMDViewMatrixNoRoll;
	OverriddenInvTranslatedViewMatrix = InvTranslatedViewMatrix = HMDViewMatrixNoRoll.GetTransposed();

	TranslatedWorldToClip = GetTranslatedViewMatrix() * GetViewToClip();
	ClipToTranslatedWorld = GetClipToView() * GetInvTranslatedViewMatrix();
}
