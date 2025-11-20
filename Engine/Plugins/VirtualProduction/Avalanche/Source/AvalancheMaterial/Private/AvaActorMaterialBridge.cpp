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

void FActorMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const AActor& Actor = InContext.Container.Get<const AActor>();

	constexpr bool bIncludeFromChildActors = true;

	Actor.ForEachComponent(bIncludeFromChildActors,
		[&InFunc, &InOptions, &InContext](UActorComponent* InComponent)
		{
			if (const FMaterialBridge* MaterialBridge = InOptions.MaterialBridgeRegistry->GetMaterialBridgeForObject(InComponent))
			{
				MaterialBridge->VisitMaterials(FMaterialBridgeVisitContext(InComponent, &InContext), InFunc, InOptions);
			}
		});
}

} // UE::Ava
