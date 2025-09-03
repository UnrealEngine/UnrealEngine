// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Implementations/PVMesher.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "PVPCGData.h"
#include "PVPCGMesher.generated.h"

class UMaterialInterface;

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGMesherSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationMesher")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGMesher", "NodeTitle", "Mesh Builder"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGMesher", "NodeTooltip", "Create a mesh for the skeleton"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::Cyan); }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{EPVRenderType::Mesh}; }

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	virtual void PostLoad() override;
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

public:	
	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ShowOnlyInnerProperties))
	FPVMesherSettings MesherSettings;

	UFUNCTION()
	TArray<FString> GetPlantProfileOptions() const
	{
		return MesherSettings.PlantProfileOptions;
	}
};

class FPVPCGMesherElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
