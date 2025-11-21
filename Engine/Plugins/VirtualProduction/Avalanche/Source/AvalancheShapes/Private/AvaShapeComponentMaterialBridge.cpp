// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapeComponentMaterialBridge.h"
#include "DynamicMeshes/AvaShapeDynMeshBase.h"

namespace UE::Ava
{

const UStruct* FShapeComponentMaterialBridge::OnGetBridgedType() const
{
	return UAvaShapeDynamicMeshBase::StaticClass();
}

EVisitFlow FShapeComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UAvaShapeDynamicMeshBase& Component = InContext.Container.Get<const UAvaShapeDynamicMeshBase>();

	for (const TPair<int32, FAvaShapeMeshData>& Pair : Component.GetMeshDatas())
	{
		if (InFunc(InContext, Pair.Value.GetMaterial()) == EVisitFlow::Break)
		{
			return EVisitFlow::Break;
		}
	}

	return EVisitFlow::Continue;
}

} // UE::Ava
