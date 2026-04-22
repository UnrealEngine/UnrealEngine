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
	/** When off (default), only the surface renders. Tick to overlay the tetrahedron wireframe. */
	UPROPERTY(EditAnywhere, Category = "Tetrahedron")
	bool bShowWireframe = false;

	UPROPERTY(EditAnywhere, Category = "Tetrahedron", meta = (EditCondition = "bShowWireframe"))
	float LineThickness = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Tetrahedron", meta = (EditCondition = "bShowWireframe"))
	FColor LineColor = FColor::Yellow;
};

namespace UE::Flesh::Private
{
	void RegisterFleshTetrahedronRenderableTypes();
}
