// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"

#include "DataTypes/PVLODTier.h"

#include "Internationalization/Text.h"

#include "Math/Color.h"

#include "Nodes/PVBaseSettings.h"

#include "UObject/NameTypes.h"

#include "PVLODTierSplitterSettings.generated.h"

/**
 * Splits one incoming LOD chain into one mesh per platform tier, each tier's LODs re-indexed from 0 and sent to
 * its own output pin.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVLODTierSplitterSettings : public UPVBaseSettings
{
	GENERATED_BODY()

	friend class FPVLODTierSplitterElement;

public:
	UPVLODTierSplitterSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationLODTierSplitter")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::Mesh }; }

	virtual TArray<EPVRenderType> GetSupportedRenderTypes() const override
	{
		return TArray{ EPVRenderType::PointData, EPVRenderType::Mesh, EPVRenderType::Bones, EPVRenderType::FoliageAttachments };
	}

	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

private:
	/** The tier count, limited to PV::Pins::MaxTierPins. Tiers past the limit have no pin. */
	int32 NumTiersWithPins() const;

	UPROPERTY(EditAnywhere, Category = "Tiers", DisplayName = "Tiers",
		meta = (TitleProperty = "TierName", PCG_NotOverridable, Tooltip =
			"The platform tiers to split the incoming LOD chain into, one output pin each.\n\nTiers may overlap and need not start at LOD 0. Only the first eight get a pin."))
	TArray<FPVLODTier> Tiers;
};

class FPVLODTierSplitterElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
