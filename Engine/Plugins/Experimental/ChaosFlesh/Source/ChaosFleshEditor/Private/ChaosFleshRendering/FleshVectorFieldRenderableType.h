// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "Math/Color.h"

#include "FleshVectorFieldRenderableType.generated.h"

UCLASS(MinimalAPI, AutoExpandCategories="")
class UDataflowFleshVectorFieldRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "VectorField")
	float LineThickness = 2.0f;

	UPROPERTY(EditAnywhere, Category = "VectorField")
	float LengthScalar = 1.0f;
};

namespace UE::Flesh::Private
{
	void RegisterFleshVectorFieldRenderableTypes();
}
