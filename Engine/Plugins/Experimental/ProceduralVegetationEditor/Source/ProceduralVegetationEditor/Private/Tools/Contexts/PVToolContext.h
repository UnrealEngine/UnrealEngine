// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Nodes/PVBaseSettings.h"

#include "PVToolContext.generated.h"

UCLASS()
class UPVToolContextObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UPVBaseSettings> NodeSettings = nullptr;

	UPROPERTY()
	TObjectPtr<const UPVData> NodeInputData = nullptr;
};
