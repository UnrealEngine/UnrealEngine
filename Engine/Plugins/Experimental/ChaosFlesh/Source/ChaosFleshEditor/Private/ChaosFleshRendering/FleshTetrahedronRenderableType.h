// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "Math/Color.h"

#include "FleshTetrahedronRenderableType.generated.h"

UCLASS(MinimalAPI, AutoExpandCategories="")
class UDataflowFleshTetrahedronRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "Tetrahedron")
	float LineThickness = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Tetrahedron")
	FColor LineColor = FColor::Yellow;
};

namespace UE::Flesh::Private
{
	void RegisterFleshTetrahedronRenderableTypes();
}
