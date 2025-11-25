// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/PVBaseSettings.h"

#include "PVObjectAvoidance.generated.h"

USTRUCT()
struct FPVColliderParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Collider")
	TSoftObjectPtr<UStaticMesh> Mesh;

	UPROPERTY(EditAnywhere, Category = "Collider")
	FTransform Transform;
};

USTRUCT()
struct FPVObjectAvoidanceParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Object Avoidance", meta=(ClampMin=0, ClampMax=10, UIMin=0, UIMax=10))
	int32 Smoothness = 0;

	UPROPERTY(EditAnywhere, Category = "Colliders")
	TArray<FPVColliderParams> Colliders;
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVObjectAvoidanceSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override
	{
		return FName(TEXT("Object Avoidance"));
	}

	virtual FText GetNodeTooltipText() const override
	{
		return FText::FromString("Object Avoidance");
	}

	virtual FLinearColor GetNodeTitleColor() const override
	{
		return FLinearColor::Yellow;
	}

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override
	{
		return TArray{EPVRenderType::PointData};
	}
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category = "Object Avoidance", meta = (ShowOnlyInnerProperties))
	FPVObjectAvoidanceParams ObjectAvoidanceSettings;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "Loop Debug", meta=(EditCondition = "bDebug", EditConditionHides))
	FLoopDebugStepper LoopDebugStepper;
#endif
};

class FPVObjectAvoidanceElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
