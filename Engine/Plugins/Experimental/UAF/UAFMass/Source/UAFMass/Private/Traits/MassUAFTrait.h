// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityTraitBase.h"
#include "MassUAFTrait.generated.h"

struct FMassEntityTemplateBuildContext;

UCLASS(MinimalAPI, BlueprintType, EditInlineNew, CollapseCategories, meta = (DisplayName = "Mass UAF Trait"))
class UMassUAFTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

	/** The asset that this Mass Entity will run in UAF */
	UPROPERTY(EditAnywhere, Category = "Asset", DisplayName = "Asset", meta = (GetAllowedClasses = "/Script/UAF.AnimNextConfig:GetAllowedAssetClasses"))
	TObjectPtr<const UObject> Asset = nullptr;

protected:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
