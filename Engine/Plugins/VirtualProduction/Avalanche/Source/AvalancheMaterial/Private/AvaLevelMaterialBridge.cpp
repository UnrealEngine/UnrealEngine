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

void FLevelMaterialBridge::OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	const ULevel& Level = InDataView.Get<const ULevel>();

	for (const AActor* Actor : Level.Actors)
	{
		if (const FMaterialBridge* MaterialBridge = InOptions.MaterialBridgeRegistry->GetMaterialBridgeForObject(Actor))
		{
			MaterialBridge->VisitMaterials(FConstDataView(Actor), InFunc, InOptions);
		}
	}
}

} // UE::Ava
