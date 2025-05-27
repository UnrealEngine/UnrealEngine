// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "LiveLinkBoneVisualizer.generated.h"

#define UE_API LIVELINK_API

class USkeletalMeshComponent;
class UMaterialInstanceDynamic;

UENUM(BlueprintType)
enum class EBoneVisualType : uint8
{
	Joint	UMETA(DisplayName = "Joint"),
	Bone	UMETA(DisplayName = "Bone"),
};

/** Instanced Static Mesh Component for drawing bones and joints on Skeletal Mesh. Only usable with SkeletalMesh Actors*/
UCLASS(MinimalAPI, ClassGroup=(PerformanceCapture), meta=(BlueprintSpawnableComponent),Transient, DisplayName = "PerformanceCaptureVisualizer")
class ULiveLinkBoneVisualizer : public UInstancedStaticMeshComponent
{
	GENERATED_BODY()

public:
	// Sets default values for this component's properties
	UE_API ULiveLinkBoneVisualizer(const FObjectInitializer& ObjectInitializer);
	
	// Called every frame
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** Get all the transforms from the skelmesh. */
	UE_API TArray<FTransform> GetJointTransforms(USkeletalMeshComponent* InSkelMeshComponent) const;

	/** Get all the bones' transforms for drawing a joint (point to point mesh). */
	UE_API TArray<FTransform> GetBoneTransforms(USkeletalMeshComponent* InSkelMeshComponent) const;
	
	/** Whether to draw joints along the length of the bone, or just at the pivot or scaled by the distance to the parent bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PerformanceCapture|Visualization")
	EBoneVisualType VisualizationType;

	/** Color to use on the instanced static meshes. Can only be set during construction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Setter="UpdateColor", Category="PerformanceCapture|Visualization")
	FLinearColor Color;

	/** Dynamic Material to use on the instanced static meshes. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="PerformanceCapture|Visualization")
	TObjectPtr<UMaterialInstanceDynamic> DynamicMaterial;

	/**
	 * Update the color for this bone visaulizer.
	 * @param NewColor New color to apply in the material.
	 */
	UFUNCTION(BlueprintCallable, Category="PerformanceCapture|Visualization")
	UE_API void UpdateColor(FLinearColor NewColor);

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

protected:
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;

private:
	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> SkelmeshComponent;
};

#undef UE_API
