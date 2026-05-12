// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "PVDistributionBaseSettings.generated.h"

UCLASS(BlueprintType, Abstract, ClassGroup = (Procedural))
class UPVDistributionBaseSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("7BF851FF"))); }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryDistributionSettingsLabel", "Distribution Settings"); }
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::None }; }
#endif
};
