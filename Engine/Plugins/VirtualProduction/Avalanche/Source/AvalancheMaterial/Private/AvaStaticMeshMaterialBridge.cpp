// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaStaticMeshMaterialBridge.h"
#include "Engine/StaticMesh.h"

namespace UE::Ava
{

const UStruct* FStaticMeshMaterialBridge::OnGetBridgedType() const
{
	return UStaticMesh::StaticClass();
}

void FStaticMeshMaterialBridge::OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	const UStaticMesh& StaticMesh = InDataView.Get<const UStaticMesh>();

	FVisitedContext Context;
	Context.Owner = InDataView;

	for (const FStaticMaterial& StaticMaterial : StaticMesh.GetStaticMaterials())
	{
		Context.Material = StaticMaterial.MaterialInterface;
		InFunc(Context);

		Context.Material = StaticMaterial.OverlayMaterialInterface;
		InFunc(Context);
	}
}

} // UE::Ava
