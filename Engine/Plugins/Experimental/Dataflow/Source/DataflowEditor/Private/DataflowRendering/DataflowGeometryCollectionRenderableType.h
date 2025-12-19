// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "Curves/LinearColorRamp.h"
#include "UObject/ObjectPtr.h"

#include "DataflowGeometryCollectionRenderableType.generated.h"

class UMaterialInterface;

UCLASS(MinimalAPI, AutoExpandCategories = "Surface|Selection, Surface|Attribute")
class UDataflowGeometryCollectionSurfaceRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowGeometryCollectionSurfaceRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	/** Show selected transforms when relevant to the selected node */
	UPROPERTY(EditAnywhere, Category = "Surface|Selection")
	bool bShowSelection = true;

	/** Material used to display the transform selection */
	UPROPERTY(EditAnywhere, Category = "Surface|Selection", meta = (EditCondition = bShowSelection))
	TObjectPtr<UMaterialInterface> SelectionMaterial = nullptr;

	/** Show vertex attribute if available from the node or the override below */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute")
	bool bShowVertexAttributeAsVertexColor = true;

	/** control whether the attribute override shoudl be used or not */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (InlineEditConditionToggle, EditCondition = bShowVertexAttributeAsVertexColor))
	bool bUseVertexAttributeOverride = false;

	/** Vertex attribute to display - if not empty this will override any attribute displayed for the node */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (EditCondition = bUseVertexAttributeOverride))
	FString VertexAttributeOverride;

	/** If true use the color ramp to color vertices from the attribute */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (EditCondition = bShowVertexAttributeAsVertexColor))
	bool bUseColorRamp = false;

	/** Color ramp to use to display an single value attribute - ignored for vector based attributes */
	UPROPERTY(EditAnywhere, Category = "Surface|Attribute", meta = (EditCondition = "bShowVertexAttributeAsVertexColor && bUseColorRamp"))
	FLinearColorRamp ColorRamp;

	const int32 GetHashFromProperties() const ;
};


UCLASS(MinimalAPI, AutoExpandCategories = "UVs")
class UDataflowGeometryCollectionUvsRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

public:
	/** UV channel to display */
	UPROPERTY(EditAnywhere, Category = "UVs", meta = (UIMIn = 0, UIMax = 7, ClampMin = 0, ClampMax = 7))
	int32 UVChannel = 0;
};

namespace UE::Dataflow::Private
{
	void RegisterGeometryCollectionRenderableTypes();
}
