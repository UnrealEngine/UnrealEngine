// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "UnrealCanvasSpatialAnnotationTypes.h"
#include "UnrealCanvasSpatialAnnotationActor.generated.h"

class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UUnrealCanvasSpatialAnnotationComponent;

UCLASS(NotPlaceable, NotBlueprintable)
class UNREALCANVASANNOTATIONS_API AUnrealCanvasSpatialAnnotationActor : public AActor
{
	GENERATED_BODY()

public:
	AUnrealCanvasSpatialAnnotationActor();

	void SetColor(FLinearColor InColor);

	void SetShapeMesh(EUnrealCanvasAnnotationShape Shape);

	void SetListedInSceneOutliner(bool bInListed) { bListedInSceneOutliner = bInListed; }

	UPROPERTY(VisibleAnywhere, Category = "Unreal Canvas Annotation")
	TObjectPtr<UUnrealCanvasSpatialAnnotationComponent> Annotation;

	UPROPERTY(VisibleAnywhere, Category = "Unreal Canvas Annotation")
	TObjectPtr<UStaticMeshComponent> ProxyMesh;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ProxyMID;

	virtual void PostLoad() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void EnsureMID();
};
