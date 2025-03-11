// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "MetaHumanCaptureSource.h"

#include "MetaHumanGenerateDepthWindowOptions.Generated.h"

UCLASS(BlueprintType)
class UMetaHumanGenerateDepthWindowOptions
	: public UObject
{
public:

	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Options")
	FString AssetName;

	UPROPERTY(EditAnywhere, Category = "Options", meta = (ContentDir))
	FDirectoryPath PackagePath;
	
	UPROPERTY(EditAnywhere, Category = "Options")
	FDirectoryPath ImageStoragePath;

	UPROPERTY(EditAnywhere, Category = "Options")
	bool bShouldCompressDepthFiles = true;

	UPROPERTY(EditAnywhere, Category = "Depth Options", 
			  meta = (Units="Centimeters",
					  ToolTip = "The minimum cm from the camera expected for valid depth information.\n Depth information closer than this will be ignored to help filter out noise.",
					  ClampMin = "0.0", ClampMax = "200.0",
					  UIMin = "0.0", UIMax = "200.0"))
	float MinDistance = 10.0;

	UPROPERTY(EditAnywhere, Category = "Depth Options", 
			  meta = (Units="Centimeters",
					  ToolTip = "The maximum cm from the camera expected for valid depth information.\n Depth information beyond this will be ignored to help filter out noise.",
					  ClampMin = "0.0", ClampMax = "200.0",
					  UIMin = "0.0", UIMax = "200.0"))
	float MaxDistance = 25.0;

	UPROPERTY(EditAnywhere, Category = "Depth Options",
			  meta = (ToolTip = "Precision of the calculated depth data. Full precision is more accurate, but requires more disk space to store."))
	EMetaHumanCaptureDepthPrecisionType DepthPrecision = EMetaHumanCaptureDepthPrecisionType::Eightieth;

	UPROPERTY(EditAnywhere, Category = "Depth Options",
			  meta = (ToolTip = "Resolution scaling applied to the calculated depth data. Full resolution is more accurate, but requires more disk space to store."))
	EMetaHumanCaptureDepthResolutionType DepthResolution = EMetaHumanCaptureDepthResolutionType::Full;

private:

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif

};