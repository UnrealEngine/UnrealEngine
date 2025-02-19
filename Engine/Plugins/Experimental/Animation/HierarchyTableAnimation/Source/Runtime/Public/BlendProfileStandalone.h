// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HierarchyTable.h"

#include "BlendProfileStandalone.generated.h"

UCLASS()
class HIERARCHYTABLEANIMATIONRUNTIME_API UBlendProfileStandalone : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category=Default)
	TObjectPtr<UHierarchyTable> Table;
};