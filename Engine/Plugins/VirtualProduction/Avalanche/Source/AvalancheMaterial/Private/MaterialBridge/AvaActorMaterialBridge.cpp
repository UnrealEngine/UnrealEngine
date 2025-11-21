// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaActorMaterialBridge.h"
#include "GameFramework/Actor.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

const UStruct* FActorMaterialBridge::OnGetBridgedType() const
{
	return AActor::StaticClass();
}

EVisitFlow FActorMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const AActor& Actor = InContext.Container.Get<const AActor>();

	constexpr bool bIncludeFromChildActors = true;

	EVisitFlow VisitFlow = EVisitFlow::Continue;

	Actor.ForEachComponent(bIncludeFromChildActors,
		[&InFunc, &InOptions, &InContext, &VisitFlow](UActorComponent* InComponent)
		{
			if (VisitFlow != EVisitFlow::Continue)
			{
				return;
			}
			if (const FMaterialBridge* MaterialBridge = InOptions.MaterialBridgeRegistry->GetMaterialBridgeForObject(InComponent))
			{
				VisitFlow = MaterialBridge->VisitMaterials(FMaterialBridgeVisitContext(InComponent, &InContext), InFunc, InOptions);
			}
		});

	return VisitFlow;
}

} // UE::Ava
