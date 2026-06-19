// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGContext.h"
#include "PCGSettings.h"
#include "Elements/PCGTimeSlicedElementBase.h"

#include "PCGFindClosestPoint.generated.h"

class FPCGMetadataAttributeBase;

UENUM()
enum class EPCGFindClosestPointOperation
{
	// N:N, 1:N, N:1 operation
	EachSourceToEachTarget,

	// NxM operation, find the closest point in every target.
	EachSourceToEveryTarget
};

/**
 * For each Source point, find the closest Target point and (optionally) copy attribute(s) from it.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGFindClosestPointSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("FindClosestPoint")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGFindClosestPointElement", "NodeTitle", "Find Closest Point"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGFindClosestPointElement", "NodeTooltip", "For each Source point, find the closest Target point and (optionally) copy attribute(s) from it."); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings")
	EPCGFindClosestPointOperation Operation = EPCGFindClosestPointOperation::EachSourceToEachTarget;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin=0))
	double SearchDistance = 20000.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	bool bCopyAttributesFromTarget = false;
};

namespace PCGFindClosestPointElement
{
	struct FExecState
	{
		double SearchDistance = 0.0;
	};

	struct FIterationState
	{
		const UPCGBasePointData* SourceData = nullptr;
		const UPCGBasePointData* TargetData = nullptr;
		UPCGBasePointData* OutputData = nullptr;
		FPCGMetadataAttributeBase* TargetPointIndexAttribute = nullptr;
	};
}

class FPCGFindClosestPointElement : public TPCGTimeSlicedElementBase<PCGFindClosestPointElement::FExecState, PCGFindClosestPointElement::FIterationState>
{
protected:
	virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual EPCGElementExecutionLoopMode ExecutionLoopMode(const UPCGSettings* Settings) const override;
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }
};
