// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CameraCalibration.h"

class UCameraCalibration;

namespace UE::MetaHuman::Private
{
FString CreateUniqueAssetName(const FString& InOriginalName, const FString& InPackagePath);
FString CreateUniqueFolderName(const FString& InDesiredFolderPath);
TObjectPtr<UCameraCalibration> DuplicateReferenceAsset(TObjectPtr<UCameraCalibration> InReferenceAsset, const FString& InPackagePath);
bool CreateCalibrationAsset(const FCameraCalibration& InCameraCalibration, const FString& InPackagePath, TObjectPtr<UCameraCalibration> OutCalibrationAsset);
void SaveDepthProcessCreatedAssets(const FString& InAssetPath);
} // namespace UE::MetaHuman::Private
