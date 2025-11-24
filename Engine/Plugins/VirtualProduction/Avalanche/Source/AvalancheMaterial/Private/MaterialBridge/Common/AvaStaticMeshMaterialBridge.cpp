// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Common/AvaStaticMeshMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeLog.h"
#include "Engine/StaticMesh.h"

namespace UE::Ava
{

const UStruct* FStaticMeshMaterialBridge::OnGetBridgedType() const
{
	return UStaticMesh::StaticClass();
}

EControlFlow FStaticMeshMaterialBridge::OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	const UStaticMesh& StaticMesh = InContext.MaterialContainer.Get<const UStaticMesh>();

	// If static mesh is compiling and visitor does not want to wait on materials, bail out.
	// NOTE: Only LockedProperties needs to be checked for EStaticMeshAsyncProperties::StaticMaterials, but there's currently no option to check for it directly.
	if (StaticMesh.IsCompiling() && !InOptions.bTryWaitOnContainerCompletion)
	{
		if (InOptions.OnContainerPendingCompletion.IsBound())
		{
			UE_LOG(LogAvaMaterialBridge, Verbose, TEXT("Material Bridge could not visit materials of static mesh '%s'. It is currently compiling."), *StaticMesh.GetName());
			return InOptions.OnContainerPendingCompletion.Execute(InContext);
		}

		UE_LOG(LogAvaMaterialBridge, Warning, TEXT("Material Bridge could not visit materials of static mesh '%s'. It is currently compiling."), *StaticMesh.GetName());
		return EControlFlow::Continue;
	}

	for (const FStaticMaterial& StaticMaterial : StaticMesh.GetStaticMaterials())
	{
		// Base Material
		{
			const FSlot Slot(StaticMaterial.MaterialInterface);
			if (InFunc(InContext, Slot) == EControlFlow::Break)
			{
				return EControlFlow::Break;
			}
		}

		// Overlay Material
		{
			const FSlot Slot(StaticMaterial.OverlayMaterialInterface);
			if (InFunc(InContext, Slot) == EControlFlow::Break)
			{
				return EControlFlow::Break;
			}
		}
	}
	return EControlFlow::Continue;
}

} // UE::Ava
