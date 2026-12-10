// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BrownConradyDULensDistortionModelHandler.h"

#include "CameraCalibrationSettings.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Models/BrownConradyDULensModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BrownConradyDULensDistortionModelHandler)

void UBrownConradyDULensDistortionModelHandler::InitializeHandler()
{
	// Initialize with DU model instead of UD
	LensModelClass = UBrownConradyDULensModel::StaticClass();
}

FVector2D UBrownConradyDULensDistortionModelHandler::ComputeDistortedUV(const FVector2D& InScreenUV) const
{
	// D-U: the polynomial maps distorted to undistorted coordinates, so distorting requires inverting it.
	// The centres must match the D-U shader and materials: undistorted coordinates are centred on 0.5 + DistortionOffset,
	// distorted ones on PrincipalPoint + DistortionOffset. Reusing the U-D functions swapped would put the principal point
	// on the wrong side whenever it is not at 0.5.
	const FVector2D DistortionOffset = CurrentState.ImageCenter.DistortionOffset;
	const FVector2D UndistortedCenter = FVector2D(0.5f, 0.5f) + DistortionOffset;
	const FVector2D DistortedCenter = CurrentState.ImageCenter.PrincipalPoint + DistortionOffset;

	return InvertDistortionPolynomial(InScreenUV, UndistortedCenter, DistortedCenter);
}

FVector2D UBrownConradyDULensDistortionModelHandler::ComputeUndistortedUV(const FVector2D& InScreenUV) const
{
	const FVector2D DistortionOffset = CurrentState.ImageCenter.DistortionOffset;
	const FVector2D UndistortedCenter = FVector2D(0.5f, 0.5f) + DistortionOffset;
	const FVector2D DistortedCenter = CurrentState.ImageCenter.PrincipalPoint + DistortionOffset;

	return ApplyDistortionPolynomial(InScreenUV, DistortedCenter, UndistortedCenter);
}

void UBrownConradyDULensDistortionModelHandler::InitDistortionMaterials()
{
	// Initialize materials
	if (DistortionPostProcessMID == nullptr)
	{
		UMaterialInterface* DistortionMaterialParent = GetDefault<UCameraCalibrationSettings>()->GetDefaultDistortionMaterial(UBrownConradyDULensDistortionModelHandler::StaticClass());
		DistortionPostProcessMID = UMaterialInstanceDynamic::Create(DistortionMaterialParent, this);
	}

	if (UndistortionDisplacementMapMID == nullptr)
	{
		UMaterialInterface* MaterialParent = GetDefault<UCameraCalibrationSettings>()->GetDefaultUndistortionDisplacementMaterial(UBrownConradyDULensDistortionModelHandler::StaticClass());
		UndistortionDisplacementMapMID = UMaterialInstanceDynamic::Create(MaterialParent, this);
	}

	if (DistortionDisplacementMapMID == nullptr)
	{
		UMaterialInterface* MaterialParent = GetDefault<UCameraCalibrationSettings>()->GetDefaultDistortionDisplacementMaterial(UBrownConradyDULensDistortionModelHandler::StaticClass());
		DistortionDisplacementMapMID = UMaterialInstanceDynamic::Create(MaterialParent, this);
	}

	DistortionPostProcessMID->SetTextureParameterValue("UndistortionDisplacementMap", UndistortionDisplacementMapRT);
	DistortionPostProcessMID->SetTextureParameterValue("DistortionDisplacementMap", DistortionDisplacementMapRT);

	SetDistortionState(CurrentState);
}