// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapeComponentMaterialBridge.h"
#include "DynamicMeshes/AvaShapeDynMeshBase.h"

namespace UE::Ava
{

const UStruct* FShapeComponentMaterialBridge::OnGetBridgedType() const
{
	return UAvaShapeDynamicMeshBase::StaticClass();
}

void FShapeComponentMaterialBridge::OnForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const
{
	const UAvaShapeDynamicMeshBase& Component = InDataView.Get<const UAvaShapeDynamicMeshBase>();

	for (const TPair<int32, FAvaShapeMeshData>& Pair : Component.GetMeshDatas())
	{
		InFunc(Pair.Value.GetMaterial());
	}
}

} // UE::Ava
