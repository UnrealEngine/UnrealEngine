// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"

#include "DataflowPhysicsAssetRenderableType.generated.h"

UCLASS(MinimalAPI)
class UDataflowPhysicsAssetRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowPhysicsAssetRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	UPROPERTY(EditAnywhere, Category = "Surface", meta = (ShowOnlyInnerProperties))
	FDataflowSimpleColorCommonRenderSettings ColorSettings;

	/** Draw the constraints (@see UE::Dataflow::RenderGeometry::AddConstraintLines for the color code) */
	UPROPERTY(EditAnywhere, Category = "Constraints")
	bool bShowConstraints = true;

	/** Size of the constraint frames and limits in cm */
	UPROPERTY(EditAnywhere, Category = "Constraints", meta = (ClampMin = 0.1, EditCondition = "bShowConstraints"))
	float ConstraintDrawSize = 10.0f;
};

namespace UE::Dataflow::Private
{
	void RegisterPhysicsAssetRenderableTypes();
}
