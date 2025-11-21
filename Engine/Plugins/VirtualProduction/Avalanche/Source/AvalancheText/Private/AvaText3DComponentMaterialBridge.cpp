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

EVisitFlow FText3DComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UText3DComponent& Component = InContext.Container.Get<const UText3DComponent>();

	EVisitFlow VisitFlow = EVisitFlow::Continue;

	if (const UText3DMaterialExtensionBase* MaterialExtension = Component.GetMaterialExtension())
	{
		MaterialExtension->ForEachMaterial(
			[&InFunc, &InContext, &VisitFlow](const UE::Text3D::Material::FMaterialParameters&, UMaterialInterface* InMaterial)->bool
			{
				VisitFlow = InFunc(InContext, InMaterial);
				return VisitFlow == EVisitFlow::Continue;
			});
	}

	return VisitFlow;
}

} // UE::Ava
