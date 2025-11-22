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

EMaterialBridgeVisitFlow FLevelMaterialBridge::OnVisitMaterials(const FVisitContext& InContext, TFunctionRef<EVisitFlow(const FVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const ULevel& Level = InContext.Container.Get<const ULevel>();

	for (AActor* Actor : Level.Actors)
	{
		if (const FMaterialBridge* MaterialBridge = InOptions.MaterialBridgeRegistry->GetMaterialBridge(FConstDataView(Actor)))
		{
			const EVisitFlow VisitFlow = MaterialBridge->VisitMaterials(FVisitContext(Actor, &InContext), InFunc, InOptions);
			if (VisitFlow == EVisitFlow::Break)
			{
				return EVisitFlow::Break;
			}
		}
	}

	return EVisitFlow::Continue;
}

} // UE::Ava
