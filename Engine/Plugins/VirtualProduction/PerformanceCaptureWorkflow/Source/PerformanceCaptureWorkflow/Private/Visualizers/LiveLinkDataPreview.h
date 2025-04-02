// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LiveLinkTypes.h"
#include "LiveLinkDataPreviewComponent.h"

#include "LiveLinkDataPreview.generated.h"

/**
 * Actor for visualizing LiveLink data in the viewport/level editor
 */

UCLASS(Blueprintable, BlueprintType, DisplayName="Live Link Data Preview Actor", Category="LiveLink")
class PERFORMANCECAPTUREWORKFLOW_API ALiveLinkDataPreview : public AActor
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	ALiveLinkDataPreview();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = LiveLink, meta=(ShowOnlyInnerProperties="true"))
	TArray<FLiveLinkSubjectName> Subjects;

	TSoftObjectPtr<UStaticMesh> BoneMesh;
	TSoftObjectPtr<UStaticMesh> JointMesh;
	TSoftObjectPtr<UStaticMesh> AxisMesh;
	TSoftObjectPtr<UStaticMesh> TransformMesh;
	TSoftObjectPtr<UStaticMesh> CameraMesh;
	TSoftObjectPtr<UStaticMesh> LocatorMesh;
	TSoftObjectPtr<UTexture2D> SpriteTexture;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = LiveLink)
	bool bDrawLabels;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = LiveLink)
	bool bEvaluateLiveLink;

	TArray<ULiveLinkDataPreviewComponent> Visualizers;
	
	UFUNCTION(CallInEditor, BlueprintCallable, DisplayName="Evaluate Live Link", Category = LiveLink)
	void SetEnableLiveLinkData(bool bNewEvaluate);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Components)
	TObjectPtr<UBillboardComponent> BillboardComponent;

	protected:

	UFUNCTION(BlueprintCallable, DisplayName="Initialize All Subjects", Category = LiveLink)
	void InitializeSubjects();

	void SetMaterialInstance(ULiveLinkDataPreviewComponent* InDataPreviewComponent);
	
	// Called every frame
	virtual void Tick(float DeltaTime) override;

	//Actor Interface
	virtual void OnConstruction(const FTransform& Transform) override;
	
	//PostEnd Actor Interface

#if WITH_EDITOR

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	virtual bool ShouldTickIfViewportsOnly() const override
	{
		return true;
	}
#endif

private:
	TArray<FLiveLinkSubjectKey> CachedSubjects;
};