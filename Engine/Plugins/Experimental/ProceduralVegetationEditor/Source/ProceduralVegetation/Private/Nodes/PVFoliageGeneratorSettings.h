// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Nodes/PVBaseSettings.h"

#include "PVFoliageGeneratorSettings.generated.h"

/**
 * Turns a grown plant into a mesh that another plant's Foliage Palette can use in place of an authored asset.
 *
 * One generator produces one mesh, so a plant with several kinds of branch uses several of these nodes.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVFoliageGeneratorSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName("ProceduralVegetationFoliageGenerator"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;

	// Nothing to draw while the output carries no mesh. The upstream Mesh Builder shows the same geometry.
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray<EPVRenderType>(); }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;
};

class FPVFoliageGeneratorElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
