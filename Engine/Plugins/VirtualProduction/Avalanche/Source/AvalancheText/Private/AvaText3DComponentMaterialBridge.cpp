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

void FText3DComponentMaterialBridge::OnForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const
{
	const UText3DComponent& Component = InDataView.Get<const UText3DComponent>();

	if (const UText3DMaterialExtensionBase* MaterialExtension = Component.GetMaterialExtension())
	{
		MaterialExtension->ForEachMaterial(
			[&InFunc](const UE::Text3D::Material::FMaterialParameters&, UMaterialInterface* InMaterial)->bool
			{
				InFunc(InMaterial);
				return true; // continue				
			});
	}
}

} // UE::Ava
