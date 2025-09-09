// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Facades/PVRenderingFacade.h"

class UInstancedStaticMeshComponent;
class UMeshComponent;
class FFoliageFacade;
class AActor;

#ifndef PV_SHOW_DEBUG_VISUALIZATION
	#define PV_SHOW_DEBUG_VISUALIZATION WITH_EDITOR && UE_BUILD_DEBUG 
#endif

namespace PV::Utilities
{
	DECLARE_DELEGATE_OneParam(FFoliageComponentCreatedCallback, UMeshComponent*);
	DECLARE_DELEGATE_OneParam(FFoliageInstanceAddedCallback, int32);
	
	void PROCEDURALVEGETATION_API AddFoliageInstancesToActor(const Facades::FFoliageFacade& InFoliageFacade, AActor* InActor, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
	void PROCEDURALVEGETATION_API AddFoliageInstances(const Facades::FFoliageFacade& InFoliageFacade, const UObject* InParent, FFoliageComponentCreatedCallback InCallback, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
}
