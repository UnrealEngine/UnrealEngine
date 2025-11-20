// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaText3DComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Extensions/Text3DMaterialExtensionBase.h"
#include "Text3DComponent.h"

namespace UE::Ava
{

const UStruct* FText3DComponentMaterialBridge::OnGetBridgedType() const
{
	return UText3DComponent::StaticClass();
}

void FText3DComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UText3DComponent& Component = InContext.Container.Get<const UText3DComponent>();

	if (const UText3DMaterialExtensionBase* MaterialExtension = Component.GetMaterialExtension())
	{
		const FMaterialBridgeVisitContext VisitContext(MaterialExtension, &InContext);

		MaterialExtension->ForEachMaterial(
			[&InFunc, &VisitContext](const UE::Text3D::Material::FMaterialParameters&, UMaterialInterface* InMaterial)->bool
			{
				InFunc(VisitContext, InMaterial);
				return true; // continue				
			});
	}
}

} // UE::Ava
