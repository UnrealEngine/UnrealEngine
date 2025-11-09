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

void FActorMaterialBridge::OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	const FMaterialBridgeRegistry& MaterialBridgeRegistry = FMaterialBridgeRegistry::Get();

	const AActor& Actor = InDataView.Get<const AActor>();

	constexpr bool bIncludeFromChildActors = true;

	Actor.ForEachComponent(bIncludeFromChildActors,
		[&MaterialBridgeRegistry, &InFunc, &InOptions](UActorComponent* InComponent)
		{
			if (const FMaterialBridge* MaterialBridge = MaterialBridgeRegistry.GetMaterialBridgeForObject(InComponent))
			{
				MaterialBridge->VisitMaterials(FConstDataView(InComponent), InFunc, InOptions);
			}
		});
}

} // UE::Ava
