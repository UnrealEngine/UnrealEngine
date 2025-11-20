// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaStaticMeshMaterialBridge.h"
#include "AvaMaterialBridgeLog.h"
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

	// If static mesh is compiling and visitor does not want to wait on materials, bail out.
	// NOTE: Only LockedProperties needs to be checked for EStaticMeshAsyncProperties::StaticMaterials, but there's currently no option to check for it directly.
	if (StaticMesh.IsCompiling() && !InOptions.bTryWaitOnOwnerCompletion)
	{
		if (InOptions.OnOwnerPendingCompletion.IsBound())
		{
			UE_LOG(LogAvaMaterialBridge, Verbose, TEXT("Material Bridge could not visit materials of static mesh '%s'. It is currently compiling."), *StaticMesh.GetName());
			InOptions.OnOwnerPendingCompletion.Execute(Context);
		}
		else
		{
			UE_LOG(LogAvaMaterialBridge, Warning, TEXT("Material Bridge could not visit materials of static mesh '%s'. It is currently compiling."), *StaticMesh.GetName());
		}
		return;
	}

	for (const FStaticMaterial& StaticMaterial : StaticMesh.GetStaticMaterials())
	{
		Context.Material = StaticMaterial.MaterialInterface;
		InFunc(Context);

		Context.Material = StaticMaterial.OverlayMaterialInterface;
		InFunc(Context);
	}
}

} // UE::Ava
