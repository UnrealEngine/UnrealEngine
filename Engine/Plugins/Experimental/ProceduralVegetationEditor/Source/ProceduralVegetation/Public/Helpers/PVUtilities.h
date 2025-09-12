// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Facades/PVRenderingFacade.h"

class UInstancedStaticMeshComponent;
class UMeshComponent;
class FFoliageFacade;
class AActor;

namespace PV::Utilities
{
	bool PROCEDURALVEGETATION_API DebugModeEnabled();

	DECLARE_DELEGATE_OneParam(FFoliageComponentCreatedCallback, UMeshComponent*);
	DECLARE_DELEGATE_OneParam(FFoliageInstanceAddedCallback, int32);
	
	void PROCEDURALVEGETATION_API AddFoliageInstancesToActor(const Facades::FFoliageFacade& InFoliageFacade, AActor* InActor, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
	void PROCEDURALVEGETATION_API AddFoliageInstances(const Facades::FFoliageFacade& InFoliageFacade, const UObject* InParent, FFoliageComponentCreatedCallback InCallback, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
}
