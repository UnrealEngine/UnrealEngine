// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "LiveLinkTypes.h"
#include "ILiveLinkClient.h"
#include "PCapMarkerVisualizer.generated.h"

class UMaterialInstanceDynamic;

UENUM(BlueprintType)
enum class EAxisSign : uint8
{
	Positive = 0	UMETA(DisplayName = "Positive"),
	Negative = 1	UMETA(DisplayName = "Negative")
};

/**
 * An Instanced Static Mesh Component to represent Motion Capture marker data locations
 */
UCLASS(ClassGroup=(PerformanceCapture), meta=(BlueprintSpawnableComponent),Transient, DisplayName = "MocapMarkerVisualizer")
class PERFORMANCECAPTUREWORKFLOW_API UPCapMarkerVisualizer : public UInstancedStaticMeshComponent
{
	GENERATED_BODY()

public:
	//Sets default values for this component's properties
	UPCapMarkerVisualizer(const FObjectInitializer& ObjectInitializer);

	//Destructor
	~UPCapMarkerVisualizer();

	//Called every frame
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** Get marker transforms defined in mocap tracking space */
	TArray<FTransform> GetMarkerTransforms();

	static void DrawLabels(TArray<FName> Labels);

	/*UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PerformanceCapture|Visualization")
	EMarkerVisualType VisualizationType;*/
	
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="PerformanceCapture|Visualization")
	TObjectPtr<UMaterialInstanceDynamic> DynamicMaterial;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	FLiveLinkSubjectName LiveLinkSubject;

	//To Do - add text labels to drawn markers
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	bool bEvaluateLiveLink;

	//To Do - add text labels to drawn markers
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	bool bDrawLabels;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	EAxisSign XAxisSign;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	EAxisSign YAxisSign;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	TArray<FTransform> MarkerLocations;

protected:
	
	virtual void OnRegister() override;
	virtual void OnUnregister() override;

private:
	
	TArray<FName> MarkerLabels;

	static float GetAxisSign(EAxisSign AxisSign)
	{
		switch (AxisSign)
		{case EAxisSign::Positive:return 1.0f; case EAxisSign::Negative:return -1.0f; default: return 1.0f;	}
	}
};
