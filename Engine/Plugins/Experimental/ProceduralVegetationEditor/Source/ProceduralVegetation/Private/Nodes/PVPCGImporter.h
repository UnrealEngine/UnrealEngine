// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "PCGSettings.h"

#include "PVPCGImporter.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGImporterSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationImporter")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGImporter", "NodeTitle", "Procedural Vegetation Importer"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGImporter", "NodeTooltip", "Create Procedural Vegetation Skeleton"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::Black); }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Skeleton")
	FFilePath SkeletonFile;
};

class FPVPCGImporterElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
