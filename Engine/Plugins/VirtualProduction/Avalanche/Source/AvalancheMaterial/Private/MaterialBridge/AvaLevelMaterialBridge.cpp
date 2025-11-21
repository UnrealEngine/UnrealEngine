// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaLevelMaterialBridge.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

const UStruct* FLevelMaterialBridge::OnGetBridgedType() const
{
	return ULevel::StaticClass();
}

EVisitFlow FLevelMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const ULevel& Level = InContext.Container.Get<const ULevel>();

	for (AActor* Actor : Level.Actors)
	{
		if (const FMaterialBridge* MaterialBridge = InOptions.MaterialBridgeRegistry->GetMaterialBridgeForObject(Actor))
		{
			const EVisitFlow VisitFlow = MaterialBridge->VisitMaterials(FMaterialBridgeVisitContext(Actor, &InContext), InFunc, InOptions);
			if (VisitFlow == EVisitFlow::Break)
			{
				return EVisitFlow::Break;
			}
		}
	}

	return EVisitFlow::Continue;
}

} // UE::Ava
