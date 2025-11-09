// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapeComponentMaterialBridge.h"
#include "DynamicMeshes/AvaShapeDynMeshBase.h"

namespace UE::Ava
{

const UStruct* FShapeComponentMaterialBridge::OnGetBridgedType() const
{
	return UAvaShapeDynamicMeshBase::StaticClass();
}

void FShapeComponentMaterialBridge::OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	const UAvaShapeDynamicMeshBase& Component = InDataView.Get<const UAvaShapeDynamicMeshBase>();

	FVisitedContext Context;
	Context.Owner = InDataView;

	for (const TPair<int32, FAvaShapeMeshData>& Pair : Component.GetMeshDatas())
	{
		Context.Material = Pair.Value.GetMaterial();
		InFunc(Context);
	}
}

} // UE::Ava
