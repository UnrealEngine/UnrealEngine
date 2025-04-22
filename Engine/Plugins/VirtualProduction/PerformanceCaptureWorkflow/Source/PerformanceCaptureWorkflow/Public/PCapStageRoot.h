// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Components/DecalComponent.h"
#include "Components/SceneCaptureComponent2D.h"

#include "PCapStageRoot.generated.h"

class USceneCaptureComponent2D;

UCLASS(Blueprintable, Abstract)
class APerformanceCaptureStageRoot : public AActor
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	APerformanceCaptureStageRoot(const FObjectInitializer& ObjectInitializer);
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite,  Category="Peformance Capture|StageRoot")
	TObjectPtr<USceneCaptureComponent2D> MapCaptureComponent;

	UPROPERTY(EditAnywhere, BlueprintReadWrite,  Category="Peformance Capture|StageRoot")
	TObjectPtr<UDecalComponent> DecalComponent;

	UPROPERTY(EditAnywhere, BlueprintReadWrite,  Category="Peformance Capture|StageRoot", meta=(tooltip="You should parent your stage meshes under this component"))
	TObjectPtr<USceneComponent> StageMeshParent;
	
};