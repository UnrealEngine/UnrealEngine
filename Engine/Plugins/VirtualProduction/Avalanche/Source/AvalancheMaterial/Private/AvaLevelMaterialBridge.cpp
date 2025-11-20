// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaLevelMaterialBridge.h"
#include "AvaMaterialBridgeRegistry.h"
#include "AvaMaterialCacheHelper.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"

namespace UE::Ava
{

const UStruct* FLevelMaterialBridge::OnGetBridgedType() const
{
	return ULevel::StaticClass();
}

void FLevelMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const ULevel& Level = InContext.Container.Get<const ULevel>();

	for (const AActor* Actor : Level.Actors)
	{
		if (const FMaterialBridge* MaterialBridge = InOptions.MaterialBridgeRegistry->GetMaterialBridgeForObject(Actor))
		{
			MaterialBridge->VisitMaterials(FMaterialBridgeVisitContext(Actor, &InContext), InFunc, InOptions);
		}
	}
}

} // UE::Ava
