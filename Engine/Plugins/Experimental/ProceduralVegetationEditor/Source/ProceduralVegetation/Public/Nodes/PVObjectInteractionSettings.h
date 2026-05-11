// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/PVBaseSettings.h"

#include "PVObjectInteractionSettings.generated.h"

UENUM()
enum class EPVCollisionType
{
	AVOID UMETA(DisplayName = "Avoid"),
	TRIM_OUTSIDE UMETA(DisplayName = "Trim Outside"),
	TRIM_INSIDE UMETA(DisplayName = "Trim Inside")
};

USTRUCT()
struct FPVColliderParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Collider")
	TSoftObjectPtr<UStaticMesh> Mesh;

	UPROPERTY(EditAnywhere, Category = "Collider")
	FTransform Transform;

	UPROPERTY(EditAnywhere, Category = "Collider")
	EPVCollisionType CollisionType = EPVCollisionType::AVOID;
	
	UPROPERTY(EditAnywhere, Category = "Collider", meta=(EditCondition = "CollisionType == EPVCollisionType::AVOID", EditConditionHides, UIMin=0, ClampMin=0))
	int32 SmoothnessAmount = 0;
	
	UPROPERTY(EditAnywhere, Category = "Collider", meta=(EditCondition = "CollisionType == EPVCollisionType::AVOID", EditConditionHides, UIMin=0, UIMax=1, ClampMin=0, ClampMax=1))
	float SmoothnessFactor = 1.0f;
};

USTRUCT()
struct FPVObjectInteractionParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Colliders")
	TArray<FPVColliderParams> Colliders;
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVObjectInteractionSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override
	{
		return FName(TEXT("Object Interaction"));
	}

	virtual FText GetNodeTooltipText() const override
	{
		return FText::FromString("Object Interaction");
	}

	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("FCFD58FF"))); }

	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryPostGrowthModifiersLabel", "Post Growth Modifiers"); }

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
	UPROPERTY(EditAnywhere, Category = "Object Interaction", meta = (ShowOnlyInnerProperties))
	FPVObjectInteractionParams ObjectInteractionSettings;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "Loop Debug", meta=(EditCondition = "bDebug", EditConditionHides))
	FLoopDebugStepper LoopDebugStepper;
#endif
};

class FPVObjectInteractionElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
