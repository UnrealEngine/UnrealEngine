// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SceneComponent.h"
#include "UnrealCanvasSpatialAnnotationTypes.h"
#include "UnrealCanvasSpatialAnnotationComponent.generated.h"

UCLASS(ClassGroup = (UnrealCanvas), meta = (BlueprintSpawnableComponent), NotBlueprintable)
class UNREALCANVASANNOTATIONS_API UUnrealCanvasSpatialAnnotationComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UUnrealCanvasSpatialAnnotationComponent();

	UPROPERTY(VisibleAnywhere, Category = "Unreal Canvas Annotation")
	FGuid Id;

	UPROPERTY(VisibleAnywhere, Category = "Unreal Canvas Annotation")
	int32 ObjectId = 0;

	UPROPERTY(EditAnywhere, Category = "Unreal Canvas Annotation")
	FString Prompt;

	UPROPERTY(EditAnywhere, Category = "Unreal Canvas Annotation")
	EUnrealCanvasAnnotationGroup Group = EUnrealCanvasAnnotationGroup::Group1;

	UPROPERTY(VisibleAnywhere, Category = "Unreal Canvas Annotation")
	FLinearColor Color = FLinearColor(0.2f, 0.5f, 0.9f, 1.0f);

	UPROPERTY(EditAnywhere, Category = "Unreal Canvas Annotation", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float FillOpacity = 0.6f;

	UPROPERTY()
	EUnrealCanvasAnnotationRenderPath RenderPath = EUnrealCanvasAnnotationRenderPath::ProxyPass;

	UPROPERTY(EditAnywhere, Category = "Unreal Canvas Annotation", meta = (EditCondition = "RenderPath == EUnrealCanvasAnnotationRenderPath::ProxyPass", EditConditionHides,
		ToolTip = "Depth-tested draws the annotation behind occluders. Always On Top draws it through them, which also makes the matte ignore occlusion for this annotation, so it is painted over anything standing in front of it."))
	EUnrealCanvasAnnotationDepthMode DepthMode = EUnrealCanvasAnnotationDepthMode::DepthTested;

	UPROPERTY(EditAnywhere, Category = "Unreal Canvas Annotation")
	bool bShowLabel = true;

	void ApplyGroupColor() { Color = UnrealCanvasAnnotationGroups::GroupColorLinear(Group); }

	//~ Begin UActorComponent Interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	//~ End UActorComponent Interface

#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditImport() override;
#endif
};
