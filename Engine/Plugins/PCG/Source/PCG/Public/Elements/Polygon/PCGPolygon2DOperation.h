// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSettings.h"
#include "Elements/Polygon/PCGPolygon2DUtils.h"

#include "PCGPolygon2DOperation.generated.h"

UENUM()
enum class EPCGPolygonOperation : uint8
{
	Union,
	Difference,
	Intersection,
	PairwiseIntersection,
	InnerIntersection,
	ExclusiveOr,
};

UENUM()
enum class EPCGPolygonOperationMetadataMode : uint8
{
	None,
	SourceOnly,
	Full
};

class FPCGPolygon2DOperationElement : public IPCGElement
{
public:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual EPCGElementExecutionLoopMode ExecutionLoopMode(const UPCGSettings* Settings) const override;
};

/**
* Applies polygon operations between polygons
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGPolygon2DOperationSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("Polygon2DOperation")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
	// @todo_pcg : presets per operation
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return PCGPolygon2DUtils::DefaultPolygonOutputPinProperties(); }
	virtual FPCGElementPtr CreateElement() const override { return MakeShared<FPCGPolygon2DOperationElement>(); }
	//~End UPCGSettings interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	EPCGPolygonOperation Operation = EPCGPolygonOperation::Intersection;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	EPCGPolygonOperationMetadataMode MetadataMode = EPCGPolygonOperationMetadataMode::Full;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bQuiet = false;
};