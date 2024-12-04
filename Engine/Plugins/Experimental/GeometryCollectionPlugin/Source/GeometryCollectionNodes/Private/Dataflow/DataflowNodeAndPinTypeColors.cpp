// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowNodeAndPinTypeColors.h"
#include "Dataflow/DataflowNode.h"
#include "Math/Color.h" 
#include "Dataflow/DataflowNodeColorsRegistry.h"

namespace UE::Dataflow
{
	void RegisterGeometryCollectionNodesColors()
	{
		static const FLinearColor CDefaultNodeBodyTintColor = FLinearColor(0.f, 0.f, 0.f, 0.5f);

		// Node colors
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Fracture", FLinearColor(1.f, 1.f, 0.8f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Terminal", FLinearColor(0.f, 0.f, 0.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Cluster", FLinearColor(.25f, 0.45f, 0.8f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Generators", FLinearColor(.4f, 0.8f, 0.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Development", FLinearColor(1.f, 0.f, 0.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Mesh", FLinearColor(1.f, 0.16f, 0.05f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("SphereCovering", FLinearColor(1.f, 0.16f, 0.05f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Edit", FLinearColor(0.f, 1.f, 0.05f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Fields", FLinearColor(.0f, 0.8f, 1.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Generators", FLinearColor(.4f, 0.8f, 0.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Materials", FLinearColor(FColor::Purple), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Math", FLinearColor(0.f, 0.4f, 0.8f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Mesh", FLinearColor(1.f, 0.16f, 0.05f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection", FLinearColor(0.55f, 0.45f, 1.0f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Development", FLinearColor(1.f, 0.f, 0.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Utilities|String", FLinearColor(0.5f, 0.f, 0.5f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Fracture", FLinearColor(1.f, 1.f, 0.8f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Utilities", FLinearColor(1.f, 1.f, 0.f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Override", FLinearColor(1.f, 0.4f, 0.4f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Sampling", FLinearColor(.1f, 1.f, 0.6f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Selection", FLinearColor(1.f, 1.f, 0.05f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Texture", FLinearColor(.1f, 1.f, 0.6f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|UV", FLinearColor(.1f, 1.f, 0.6f), CDefaultNodeBodyTintColor);

		// PinType colors
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FManagedArrayCollection", FLinearColor(0.353393f, 0.454175f, 1.0f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("float", FLinearColor(0.357667f, 1.f, 0.06f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("double", FLinearColor(0.039216f, 0.666667f, 0.f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("byte", FLinearColor(0.f, 0.16f, 0.13127f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("int32", FLinearColor(0.013575f, 0.77f, 0.429609f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("bool", FLinearColor(0.3f, 0.f, 0.f, 1.f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FString", FLinearColor(1.f, 0.f, 0.660537f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FName", FLinearColor(0.607717f, 0.224984f, 1.f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FText", FLinearColor(0.8f, 0.2f, 0.4f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FVector", FLinearColor(1.f, 0.591255f, 0.016512f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FTransform", FLinearColor(1.f, 0.172585f, 0.f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FRotator", FLinearColor(0.353393f, 0.454175f, 1.f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("TArray<FString>", FLinearColor(1.0f, 0.172585f, 0.0f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FBox", FLinearColor(0.013575f, 0.770000f, 0.429609f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FSphere", FLinearColor(0.2f, 0.6f, 1.f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FDataflowAnyType", FLinearColor(0.3f, 0.3f, 0.3f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("FDataflowTransformSelection", FLinearColor(0.f, 0.9f, 0.0f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("TArray<TObjectPtr<UMaterial>>", FLinearColor(0.f, 0.2f, 0.0f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("TArray<TObjectPtr<UMaterialInterface>>", FLinearColor(0.f, 0.4f, 0.0f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("TArray<FGeometryCollectionAutoInstanceMesh>", FLinearColor(0.f, 0.6f, 0.0f, 1.0f));
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_COLORS_BY_TYPE("TObjectPtr<UStaticMesh>", FLinearColor(0.f, 0.8f, 0.0f, 1.0f));
	}
}
