// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapeComponentMaterialBridge.h"
#include "DynamicMeshes/AvaShapeDynMeshBase.h"

namespace UE::Ava
{

const UStruct* FShapeComponentMaterialBridge::OnGetBridgedType() const
{
	return UAvaShapeDynamicMeshBase::StaticClass();
}

void FShapeComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UAvaShapeDynamicMeshBase& Component = InContext.Container.Get<const UAvaShapeDynamicMeshBase>();

	for (const TPair<int32, FAvaShapeMeshData>& Pair : Component.GetMeshDatas())
	{
		InFunc(InContext, Pair.Value.GetMaterial());
	}
}

} // UE::Ava
