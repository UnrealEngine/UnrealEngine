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

void FStaticMeshMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UStaticMesh& StaticMesh = InContext.Container.Get<const UStaticMesh>();

	// If static mesh is compiling and visitor does not want to wait on materials, bail out.
	// NOTE: Only LockedProperties needs to be checked for EStaticMeshAsyncProperties::StaticMaterials, but there's currently no option to check for it directly.
	if (StaticMesh.IsCompiling() && !InOptions.bTryWaitOnContainerCompletion)
	{
		if (InOptions.OnContainerPendingCompletion.IsBound())
		{
			UE_LOG(LogAvaMaterialBridge, Verbose, TEXT("Material Bridge could not visit materials of static mesh '%s'. It is currently compiling."), *StaticMesh.GetName());
			InOptions.OnContainerPendingCompletion.Execute(InContext);
		}
		else
		{
			UE_LOG(LogAvaMaterialBridge, Warning, TEXT("Material Bridge could not visit materials of static mesh '%s'. It is currently compiling."), *StaticMesh.GetName());
		}
		return;
	}

	for (const FStaticMaterial& StaticMaterial : StaticMesh.GetStaticMaterials())
	{
		InFunc(InContext, StaticMaterial.MaterialInterface);
		InFunc(InContext, StaticMaterial.OverlayMaterialInterface);
	}
}

} // UE::Ava
