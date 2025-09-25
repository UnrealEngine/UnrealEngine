// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "PVEditorSettings.generated.h"

UCLASS(MinimalAPI, config=EditorPerProjectUserSettings, meta = (DisplayName = "Procedural Vegetation Editor Settings"))
class UPVEditorSettings : public UObject
{
	GENERATED_BODY()
public:
	/** Color used for data pins of type GrowthData */
	UPROPERTY(EditAnywhere, config, Category = Node, meta = (HideAlphaChannel))
	FLinearColor GrowthDataPinColor = FColor(239, 239, 239);

	/** Color used for data pins of type MeshData */
	UPROPERTY(EditAnywhere, config, Category = Node, meta = (HideAlphaChannel))
	FLinearColor MeshDataPinColor = FColor(3, 234, 234);

	/** Color used for data pins of type FoliageMeshData */
	UPROPERTY(EditAnywhere, config, Category = Node, meta = (HideAlphaChannel))
	FLinearColor FoliageMeshDataPinColor = FColor(0, 255, 0);

	UPROPERTY(EditAnywhere, config, Category = Debug)
	bool bShowMannequin = false;

	UPROPERTY(EditAnywhere, config, Category = Debug)
	float MannequinOffset = 0.0f;

	UPROPERTY(EditAnywhere, config, Category = Debug)
	bool bShowScaleVisualization = false;
};
