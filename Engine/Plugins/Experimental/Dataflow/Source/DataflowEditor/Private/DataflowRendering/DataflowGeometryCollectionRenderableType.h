// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "Curves/LinearColorRamp.h"
#include "UObject/ObjectPtr.h"

#include "DataflowGeometryCollectionRenderableType.generated.h"

class UMaterialInterface;

UCLASS(MinimalAPI, AutoExpandCategories = "Surface|Selection, Surface|Attribute")
class UDataflowGeometryCollectionRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowGeometryCollectionRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	/** Show selected transforms when relevant to the selected node */
	UPROPERTY(EditAnywhere, Category = "Surface|Selection")
	bool bShowSelection = true;

	/** Material used to display the transform selection */
	UPROPERTY(EditAnywhere, Category = "Surface|Selection", meta = (EditCondition = "bShowSelection"))
	TObjectPtr<UMaterialInterface> SelectionMaterial = nullptr;

	/** Show vertex attribute if available from the node or the override below */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute")
	bool bShowVertexAttributeAsVertexColor = true;

	/** Vertex attribute to display - if not empty this will override any attribute displayed fro the node */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (EditCondition = "bShowVertexAttributeAsVertexColor"))
	FString VertexAttributeOverride;

	/** If true use the color ramp to color vertices from the attribute */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (EditCondition = "bShowVertexAttributeAsVertexColor"))
	bool bUseColorRamp = false;

	/** Vertex attribute to display - if not empty this will override any attribute displayed for the node */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (EditCondition = "bShowVertexAttributeAsVertexColor && bUseColorRamp"))
	FLinearColorRamp ColorRamp;

	const int32 GetHashFromProperties() const ;
};

namespace UE::Dataflow::Private
{
	void RegisterGeometryCollectionRenderableTypes();
}
