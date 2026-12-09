// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "DataTypes/PVData.h"

#include "Implementations/PVBoneBuilder.h"

#include "Nodes/PVBaseSettings.h"

#include "PVBoneBuilderSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVBoneBuilderSettings : public UPVBaseSettings
{
	GENERATED_BODY()

	friend class FPVBoneBuilderElement;

public:
	/** Moves an older Strength value into BoneParams.ReductionStrength. */
	virtual void PostLoad() override;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationBoneBuilder")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{EPVRenderType::Bones, EPVRenderType::Mesh}; }
	virtual TArray<EPVRenderType> GetSupportedRenderTypes() const override { return TArray{ EPVRenderType::Bones, EPVRenderType::Mesh, EPVRenderType::FoliageAttachments }; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category = "Bones", DisplayName = "Overwrite Existing Bones",
		meta = (PCG_Overridable, Tooltip =
			"Rebuild the bone hierarchy the input already has.\n\nOff: an input with bones passes through unchanged. An input with no bones is always built."))
	bool bOverwriteExistingBones = false;

	UPROPERTY(EditAnywhere, Category = "Bones", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FPVBoneBuilderParams BoneParams;

	//~ A CoreRedirect cannot map a float onto a struct member, so PostLoad moves it instead.
	UPROPERTY()
	float Strength_DEPRECATED = 0.0f;
};

class FPVBoneBuilderElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
