// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGSettings.h"

#include "PCGMegaPlantImporter.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantImporterSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantImporter")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantImporter", "NodeTitle", "MegaPlant Importer"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantImporter", "NodeTooltip", "Create MegaPlant skeleton"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::Black); }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{ EMegaPlantRenderType::Skeleton }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Skeleton")
	FFilePath SkeletonFile;
};

class FPCGMegaPlantImporterElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
