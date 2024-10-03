// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorState/EditorState.h"
#include "LevelEditorCameraEditorState.generated.h"

UCLASS()
class ULevelEditorCameraEditorState : public UEditorState
{
	GENERATED_UCLASS_BODY()

	//~ Begin UEditorState Interface
	virtual FText GetCategoryText() const override;
private:
	virtual bool CaptureState() override;
	virtual bool RestoreState() const override;
	//~ End UEditorState Interface

private:
	// Camera position
	UPROPERTY(EditAnywhere, Category = Camera)
	FVector CameraLocation;

	// Camera rotation
	UPROPERTY(EditAnywhere, Category = Camera)
	FRotator CameraRotation;

	// Camera FOV Angle
	UPROPERTY(EditAnywhere, Category = Camera)
	float CameraFOVAngle;
};
