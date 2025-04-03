// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PCapStageRoot.generated.h"

class USceneCaptureComponent2D;

UCLASS(Blueprintable, Abstract)
class APerformanceCaptureStageRoot : public AActor
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	APerformanceCaptureStageRoot(const FObjectInitializer& ObjectInitializer);
	

	UFUNCTION(BlueprintImplementableEvent, BlueprintCallable, Category="Performance Capture|StageRoot")
	void SetGridVisiblity(bool NewVisibility);

	UFUNCTION(BlueprintImplementableEvent, BlueprintCallable, Category="Performance Capture|StageRoot")
	void SetStageGhostVisiblity(bool NewVisibility);
	
	UPROPERTY(EditAnywhere, BlueprintReadOnly,  Category="Peformance Capture|StageRoot")
	TObjectPtr<USceneCaptureComponent2D> MapCaptureComponent;
};