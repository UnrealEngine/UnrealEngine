// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "PVPCGData.h"
#include "PVPCGFoliage.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGFoliageSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationFoliage")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGFoliage", "NodeTitle", "Foliage Palette"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGFoliage", "NodeTooltip", "Foliage setup for the tree"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Green; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{EPVRenderType::Mesh, EPVRenderType::Foliage}; }

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

protected:
	UPROPERTY()
	FGuid ReferencedMegaPlantData;

	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Meshes", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bOverrideFoliage = false;

	UPROPERTY(EditAnywhere, Category = "Meshes", Meta = (EditCondition="bOverrideFoliage", AllowedClasses = "/Script/Engine.StaticMesh,/Script/Engine.SkeletalMesh"))
	TArray<TSoftObjectPtr<UObject>> FoliageMeshes;
};

class FPVPCGFoliageElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;

public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
};
