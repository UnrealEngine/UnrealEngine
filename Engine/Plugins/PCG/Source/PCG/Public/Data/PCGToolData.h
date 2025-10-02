// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGModule.h"

#include "StructUtils/InstancedStruct.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PCGToolData.generated.h"

class AActor;
class USplineComponent;
class UPCGPointArrayData;
class UPCGComponent;

USTRUCT()
struct FPCGInteractiveToolWorkingBaseData
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingBaseData() = default;
	virtual ~FPCGInteractiveToolWorkingBaseData() = default;
};

/** The tool data stored on the graph itself. Informs the UI. */
USTRUCT(BlueprintType)
struct FPCGGraphToolData
{
	GENERATED_BODY()

	PCG_API FPCGGraphToolData();
	virtual ~FPCGGraphToolData() = default;
	
	UPROPERTY(EditAnywhere, Category = Tool)
	FText DisplayName;
	
	UPROPERTY(EditAnywhere, Category = Tool)
	TArray<FString> CompatibleToolTags;

	UPROPERTY(EditAnywhere, Category = Tool)
	TSubclassOf<AActor> InitialActorClassToSpawn;
};

USTRUCT(BlueprintType)
struct FPCGInteractiveToolWorkingDataContainer
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingDataContainer() = default;
	virtual ~FPCGInteractiveToolWorkingDataContainer() = default;
	
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Tool Data")
	TMap<FName, TInstancedStruct<FPCGInteractiveToolWorkingBaseData>> ToolData;
};