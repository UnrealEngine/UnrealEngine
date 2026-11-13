// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "UnrealCanvasSpatialAnnotationsSettings.generated.h"

UENUM()
enum class EUnrealCanvasAnnotationCaptureStage : uint8
{
	PrePostProcess = 0 UMETA(DisplayName = "Pre Post-Process (linear HDR)"),
	PostTonemap    = 1 UMETA(DisplayName = "Post Tonemap"),
	PostFinal      = 2 UMETA(DisplayName = "Post Final (after FXAA/SMAA)"),
};

UCLASS(Config = EditorPerProjectUserSettings, defaultconfig, meta = (DisplayName = "Unreal Canvas Spatial Annotations"))
class UUnrealCanvasSpatialAnnotationsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	UPROPERTY(Config, EditAnywhere, Category = "Capture", meta = (DisplayName = "Capture Stage"))
	EUnrealCanvasAnnotationCaptureStage CaptureStage = EUnrealCanvasAnnotationCaptureStage::PostFinal;

	UPROPERTY(Config, EditAnywhere, Category = "3D Annotations", meta = (DisplayName = "Persist New Annotations To Level",
		ToolTip = "New annotations are saved with the level. Turn this off to make them scratch work that leaves no trace in the level: proxies are not saved, annotated and tagged actors keep neither the component nor its stencil state, and placing one no longer marks the level dirty. Only affects annotations created from now on; use Persist to Level to commit ones already placed."))
	bool bPersistNewAnnotationsToLevel = true;

	UPROPERTY(Config, EditAnywhere, Category = "3D Annotations", meta = (DisplayName = "Annotated Objects Always On Top",
		ToolTip = "Draw annotated objects through occluders. This also makes the matte ignore occlusion, so annotated geometry is painted over anything standing in front of it."))
	bool bAnnotatedAlwaysOnTop = false;
};
