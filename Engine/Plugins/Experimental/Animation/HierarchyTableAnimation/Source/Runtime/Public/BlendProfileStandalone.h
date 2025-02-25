// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HierarchyTable.h"

#include "BlendProfileStandalone.generated.h"

UENUM()
enum class EBlendProfileStandaloneType
{
	WeightFactor,
	TimeFactor,
	BlendMask
};

UCLASS()
class HIERARCHYTABLEANIMATIONRUNTIME_API UBlendProfileStandalone : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category=Default, AssetRegistrySearchable)
	EBlendProfileStandaloneType Type;

	UPROPERTY(VisibleAnywhere, Category=Default)
	TObjectPtr<UHierarchyTable> Table;

#if WITH_EDITOR
	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
#endif
};

