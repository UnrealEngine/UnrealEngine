// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaActorMaterialBridge.h"
#include "AvaMaterialBridgeRegistry.h"
#include "GameFramework/Actor.h"

namespace UE::Ava
{

const UStruct* FActorMaterialBridge::OnGetBridgedType() const
{
	return AActor::StaticClass();
}

void FActorMaterialBridge::OnForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const
{
	const FMaterialBridgeRegistry& MaterialBridgeRegistry = FMaterialBridgeRegistry::Get();

	const AActor& Actor = InDataView.Get<const AActor>();

	Actor.ForEachComponent(InOptions.bIncludeAttachedMaterials,
		[&MaterialBridgeRegistry, &InFunc, &InOptions](UActorComponent* InComponent)
		{
			if (const FMaterialBridge* MaterialBridge = MaterialBridgeRegistry.GetMaterialBridgeForObject(InComponent))
			{
				MaterialBridge->ForEachUsedMaterial(FConstDataView(InComponent), InFunc, InOptions);
			}
		});
}

} // UE::Ava
