// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Facades/MegaPlantRenderingFacade.h"

class UInstancedStaticMeshComponent;
class UMeshComponent;
class FFoliageFacade;
class AActor;

namespace MegaPlants::Utilities
{
	DECLARE_DELEGATE_OneParam(FFoliageComponentCreatedCallback, UMeshComponent*);
	DECLARE_DELEGATE_OneParam(FFoliageInstanceAddedCallback, int32);
	
	void MEGAPLANTS_API AddFoliageInstancesToActor(const Facades::FFoliageFacade& InFoliageFacade, AActor* InActor, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
	void MEGAPLANTS_API AddFoliageInstances(const Facades::FFoliageFacade& InFoliageFacade, const UObject* InParent, FFoliageComponentCreatedCallback InCallback, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
}
