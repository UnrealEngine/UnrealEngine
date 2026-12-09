// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SimulationPrefabFactory.h"

#include "EntityPrefab.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "SimulationEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimulationPrefabFactory)

#define LOCTEXT_NAMESPACE "SimulationPrefabFactory"

USimulationPrefabFactory::USimulationPrefabFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UEntityPrefab::StaticClass();
}

bool USimulationPrefabFactory::CanCreateNew() const
{
	return UE::SimulationEntityStatics::bAllowCustomSimulationEntities;
}

FString USimulationPrefabFactory::GetDefaultNewAssetName() const
{
	return TEXT("NewSimulationPrefab");
}

UObject* USimulationPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	return CastChecked<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(verse::simulation_entity::StaticClass(), InParent, Name, BPTYPE_Normal));
}

UObject* USimulationPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return FactoryCreateNew(Class, InParent, Name, Flags, Context, Warn, NAME_None);
}

FText USimulationPrefabFactory::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Simulation Prefab");
}

#undef LOCTEXT_NAMESPACE
