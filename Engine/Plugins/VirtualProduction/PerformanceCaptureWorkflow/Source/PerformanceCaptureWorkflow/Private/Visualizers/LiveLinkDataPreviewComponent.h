// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LiveLinkTypes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Roles/LiveLinkAnimationTypes.h"
#include "Roles/LiveLinkLocatorTypes.h"
#include "Roles/LiveLinkTransformTypes.h"
#include "LiveLinkDataPreviewComponent.generated.h"

class FCanvas;
class UFont;
class FPrimitiveDrawInterface;
class FSceneView;

UENUM(BlueprintType)
enum class ELiveLinkVisualBoneType : uint8
{
	Joint = 0		UMETA(DisplayName = "Joint", Toolip = "For use drawing the location of a joint"),
	Bone = 1		UMETA(DisplayName = "Bone", Toolip = "For use drawing a bone pointing at the next child in a chain")
};

/**
 * An instance static mesh component for drawing LiveLink subject data in-level. Support drawing Transforms, Locators, Skeletons and Cameras
 */
UCLASS(ClassGroup=(LiveLink), Transient, DisplayName = "Live Link Data Preview")
class PERFORMANCECAPTUREWORKFLOW_API ULiveLinkDataPreviewComponent : public UInstancedStaticMeshComponent
{
	GENERATED_BODY()

	public:

	//Sets default values for this component's properties
	ULiveLinkDataPreviewComponent(const FObjectInitializer& ObjectInitializer);

	//Called every frame
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = LiveLink)
	FLiveLinkSubjectName SubjectName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=LiveLink)
	bool bEvaluateLiveLink;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="PerformanceCapture|Visualization")
	bool bDrawLabels;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="PerformanceCapture|Visualization")
	ELiveLinkVisualBoneType BoneVisualType = ELiveLinkVisualBoneType::Bone;

	UFUNCTION(BlueprintCallable, Category="PerformanceCapture|Visualization")
	void SetEvaluateLiveLinkData(bool bNewEvaluateLiveLink) { bEvaluateLiveLink = bNewEvaluateLiveLink; }

	UFUNCTION(BlueprintCallable, Category="PerformanceCapture|Visualization")
	void SetDrawLabels(bool bNewDrawLabel) { bDrawLabels = bNewDrawLabel; }
	
	bool bIsDirty;
	
#if WITH_EDITOR

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	
#endif
	
protected:
	
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	
	void CreateInstances();
	
	TArray<FTransform> GetJointTransforms() const;
	TArray<FTransform> GetBoneTransforms() const;
	TArray<FVector> GetLocatorPositions() const;
	FTransform GetSingleTransform() const;;

private:
	
	TArray<FName> MarkerLabels;

	void CacheSkeletalAnimationData(const FLiveLinkSkeletonStaticData* InStaticData, const FLiveLinkAnimationFrameData* InFrameData);
	
	FLiveLinkSkeletonStaticData CachedSkeletonData;
	FLiveLinkAnimationFrameData CachedAnimationData;

	
	void GetTransformRootSpace(const int32 InTransformIndex, FTransform& OutTransform) const;

	mutable TArray<TPair<bool, FTransform>> CachedRootSpaceTransforms;
	mutable TArray<TPair<bool, TArray<int32>>> CachedChildTransformIndices;
	static bool IsValidTransformIndex(int32 InTransformIndex, FLiveLinkAnimationFrameData AnimData);
	
};
